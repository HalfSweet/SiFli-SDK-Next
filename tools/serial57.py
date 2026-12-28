"""Bounded subset of the SiFli UART debug protocol for SF32LB52 and SF32LB57 boards.

Programs can be loaded into SRAM on SF32LB57 only.
"""

import struct
import sys
import time
from contextlib import contextmanager
from enum import Enum

import serial

from .config import ConfigError
from .resources import RETAINED_SIZE

BAUD_RATE = 1_000_000  # The debug link works at this rate only.
IDR, CPUID, VTOR = 0x5000B004, 0xE000ED00, 0xE000ED08
# SID and CID identify the series. The package and revision fill the lower half.
SERIES = {0xC204: "SF32LB52", 0xC205: "SF32LB57"}
# Chips of SF32LB57-LCD, Mosaico and SF32LB52-LCD, with the address of the NOR that each one boots from.
TESTED_IDRS = {0xC2051C01: 0x12000000, 0xC2050F01: 0x14000000, 0xC2040303: 0x12000000}
CSR, CFGR, DLL1CR = 0x50000020, 0x50000024, 0x5000002C
HXT_CR1 = 0x500CA06C
CPACR, CCR = 0xE000ED88, 0xE000ED14
AIRCR, CFSR, HFSR = 0xE000ED0C, 0xE000ED28, 0xE000ED2C
DHCSR, DCRSR, DCRDR, DEMCR = 0xE000EDF0, 0xE000EDF4, 0xE000EDF8, 0xE000EDFC
CODE, DATA, STACK = 0x20010000, 0x20020000, 0x20030000


class RamLayout(Enum):
    """Allowed pairs of writable RAM base and initial MSP for the fixed CODE address."""

    STANDARD = (DATA, STACK)
    LARGE = (0x20050000, 0x2007F800)  # The top 2 KiB belong to the IPC queues.

    @classmethod
    def select(cls, code, ram):
        for layout in cls:
            data, stack = layout.value
            if (
                code["origin"] == CODE
                and code["size"] == data - CODE
                and ram["origin"] == data
                and ram["size"] == stack - data
            ):
                return layout
        raise ConfigError("unsupported SF32LB57 HCPU SRAM layout")

    def vectors(self, payload):
        data, end = self.value
        if not 8 <= len(payload) <= data - CODE or len(payload) % 4:
            raise ConfigError("invalid SF32LB57 code window")
        stack, entry = struct.unpack_from("<II", payload)
        if stack != end - RETAINED_SIZE or not entry & 1 or not CODE <= entry < CODE + len(payload):
            raise ConfigError("invalid SF32LB57 vectors")
        return stack, entry


def read_console(link, timeout, *, on_line=None):
    """Collect a finite SF32LB57-LCD test run, including the final board status."""
    start = time.monotonic()
    lines = []
    partial = b""
    while time.monotonic() - start < timeout:
        line = link.uart.read_until(b"\n", size=256)
        if not line:
            continue
        if on_line is None:
            text = line.decode("ascii", errors="replace").strip()
        else:
            # A timeout can split a prompt. Keep its bounded prefix so the
            # suffix of a long or incomplete line cannot trigger a response.
            partial = (partial + line)[:256]
            if not line.endswith(b"\n"):
                continue
            text = partial.removesuffix(b"\n").removesuffix(b"\r").decode("ascii", errors="replace")
            partial = b""
            on_line(text)
        print(text, flush=True)
        lines.append(text)
        if text in ("SF32LB57-LCD PASS", "SF32LB57-LCD FAIL") or "BL2 INVALID" in text:
            break
    elapsed = time.monotonic() - start
    return lines, elapsed


def verify_dll1(link):
    # Check the actual source, HCLK /1, APB /2 and /64, and DLL1 lock and dividers.
    csr, cfgr, dll, hxt = (link.read(a) for a in (CSR, CFGR, DLL1CR, HXT_CR1))
    registers = f"CSR={csr:#010x} · CFGR={cfgr:#010x} · DLL1CR={dll:#010x} · HXT_CR1={hxt:#010x}"
    if (
        csr & 0x1003 != 0x1003
        or cfgr & 0x77FF != 0x6101
        or dll & 0x8000603D != 0x80002025
        or not hxt & (1 << 5)
    ):
        raise ConfigError(f"expected locked DLL1 at 240 MHz: {registers}")
    cpacr = link.read(CPACR)
    if cpacr & 0xF00000 != 0xF00000:
        raise ConfigError(f"CP10/CP11 access disabled: CPACR={cpacr:#x}")
    print(f"FPU enabled · CPACR={cpacr:#010x}")
    print(f"Clock verified · HCPU 240 MHz · PERI 48 MHz · {registers}")


def uart_port(port: str, baud_rate=BAUD_RATE) -> serial.Serial:
    """Prepare a port for a with statement, with RTS and DTR released from the start.

    A board can wire them to its reset or its supply.
    """
    if not port.strip():
        raise ConfigError("select the board's USB-UART explicitly with --port DEVICE")
    uart = serial.Serial(
        port=None, baudrate=baud_rate, timeout=0.5, write_timeout=1, exclusive=True
    )
    uart.rts = uart.dtr = False
    uart.port = port
    return uart


@contextmanager
def connect(port: str, *, reset=False):
    """Open the debug link of USART1. It works only while the UART runs at 1 Mbaud on its pads.

    With reset, a chip that does not answer is reset through RTS and reached during its boot ROM.
    """
    with uart_port(port) as uart:
        time.sleep(0.08)
        link = DebugLink(uart)
        try:
            link.enter()
        except ConfigError:
            if not reset or not link.reset_to_rom():
                raise
            link.enter()
        try:
            yield link
        finally:
            if link.active:
                link.leave()


class LinkError(ConfigError):
    """The chip did not answer, or console output of the firmware mixed with the answer."""


class DebugLink:
    def __init__(self, uart):
        self.uart = uart
        self.active = False

    def _frame(self, command, response, size=0):
        self.uart.write(struct.pack("<2sHBB", b"~y", len(command), 0x10, 0) + command)
        self.uart.flush()
        if response is None:  # SYSRESETREQ interrupts the reply.
            return
        if not self.uart.read_until(b"~y", size=8192).endswith(b"~y"):
            raise LinkError(
                "UART debug timeout. Check the USB-UART and close serial monitors. "
                "The running firmware must keep USART1 at 1000000 baud."
            )
        if self.uart.read(4) != struct.pack("<HBB", size + 2, 0x10, 0):
            raise LinkError("invalid UART debug frame header")
        data = self.uart.read(size + 2)
        if len(data) != size + 2 or data[0] != response or data[-1] != 6:
            raise LinkError(f"invalid UART debug acknowledgement, expected {response:#x}")
        return data[1:-1]

    def enter(self):
        self.uart.reset_input_buffer()
        self._frame(b"ATSF32\x05!", 0xD1)
        self.active = True

    def leave(self):
        self.active = False
        self._frame(b"ATSF32\x18!", 0xD0)

    def identify(self, *, series="SF32LB57", any_package=False, nor=None):
        """Programming accepts every package of the series. RAM runs need the tested revision.

        nor is the base address of the NOR to program, if any. Without a series,
        every supported one passes.
        """
        chip = self.read(IDR)
        found = SERIES.get(chip >> 16)
        if found is None or found != (series or found):
            expected = series or " or ".join(SERIES.values())
            raise ConfigError(
                f"expected {expected}, found {found or 'an unknown chip'} (IDR={chip:#010x})"
            )
        series = found
        if not any_package and chip not in TESTED_IDRS:
            raise ConfigError(f"unverified {series} chip revision (IDR={chip:#010x})")
        boots = TESTED_IDRS.get(chip, nor)
        if nor is not None and boots != nor:
            raise ConfigError(
                f"this chip (IDR={chip:#010x}) boots from NOR at {boots:#x}, "
                f"but the product is for {nor:#x}. Check the board and the port."
            )
        cpu = self.read(CPUID)
        if cpu != 0x410FD214:
            raise ConfigError(f"unexpected {series} CPU (CPUID={cpu:#010x})")
        vector = self.read(VTOR)
        print(f"{series} · IDR={chip:#010x} · CPUID={cpu:#010x} · VTOR={vector:#010x}", flush=True)
        return vector

    def reset_to_rom(self):
        """Reset through RTS and wait for the first output of the boot ROM."""
        self.uart.rts = True
        time.sleep(0.12)
        self.uart.reset_input_buffer()
        self.uart.rts = False
        return self.uart.read_until(b"SFBL").endswith(b"SFBL")

    def restart(self):
        """Reset the chip over the debug link, or through RTS if it does not answer."""
        for _ in range(3 if self.uart.baudrate == BAUD_RATE else 0):
            try:
                self.enter()
            except LinkError:  # The firmware can print into the answer.
                continue
            self._put(AIRCR, 0x05FA0004)
            # The link outlives the reset and would keep the input from the firmware.
            self.uart.read_until(b"SFBL")
            self.leave()
            return
        self.uart.rts = True
        time.sleep(0.12)
        self.uart.rts = False

    def reset_installed(self, base):
        """Reset through RTS and switch the shared UART to the firmware console."""
        if self.identify() != base or self.read(DEMCR) & 1 or self.read(DHCSR) & 0x20003:
            raise ConfigError("unexpected boot address or debugger attached")
        self.leave()
        self.uart.rts = True
        try:
            time.sleep(0.12)
            self.uart.reset_input_buffer()
        finally:
            self.uart.rts = False

    def _read(self, addr, size):
        return self._frame(b"@r" + struct.pack("<IH", addr, size // 4), 0xD2, size)

    def read(self, addr):
        return int.from_bytes(self._read(addr, 4), "little")

    def _write(self, addr, data):
        command = b"@w" + struct.pack("<IH", addr, len(data) // 4) + data
        self._frame(command, None if addr == AIRCR else 0xD3)

    def _put(self, addr, value):
        self._write(addr, struct.pack("<I", value))

    def _register(self, number, value=None):
        if value is not None:
            self._put(DCRDR, value)
        self._put(DCRSR, number | (0x10000 if value is not None else 0))
        if not self.read(DHCSR) & (1 << 16):
            raise ConfigError("Cortex-M register transfer failed")
        return self.read(DCRDR)

    def _halt_in_rom(self, demcr):
        # Catch reset, return the original vector-catch policy, then check ROM handoff.
        self._put(DEMCR, demcr | 1)
        self.active = False
        self._put(AIRCR, 0x05FA0004)
        time.sleep(0.02)
        self.enter()
        self._put(DHCSR, 0xA05F0003)
        time.sleep(0.02)
        self._put(DEMCR, demcr)
        if not self.read(DHCSR) & (1 << 17):
            raise ConfigError("Cortex-M did not halt")
        if self._register(15) >= 0x10000 or self._register(16) & 0x010001FF != 0x01000000:
            raise ConfigError("expected Thumb thread context inside HCPU ROM")
        if self.read(CSR) & 0x1003 != 0x1001 or self.read(CFGR) & 0xFF != 1:
            raise ConfigError("expected 48 MHz system and peripheral clocks at ROM handoff")

    def launch(self, payload, layout=RamLayout.STANDARD):
        if not isinstance(layout, RamLayout):
            raise ConfigError("unsupported SF32LB57 HCPU SRAM layout")
        stack, entry = layout.vectors(payload)
        for offset in range(0, len(payload), 256):
            data = payload[offset : offset + 256]
            self._write(CODE + offset, data)
            if self._read(CODE + offset, len(data)) != data:
                raise ConfigError(f"SRAM readback failed at {CODE + offset:#x}")
        self._register(13, stack)
        self._register(15, entry)
        if self._register(13) != stack or self._register(15) != entry & ~1:
            raise ConfigError("initial SP/PC readback failed")
        print(f"Verified {len(payload)} bytes in SRAM · MSP={stack:#x} · entry={entry:#x}")
        self._put(DHCSR, 0xA05F0001)
        time.sleep(0.025)
        self.leave()
        time.sleep(0.025)
        self.uart.write(b"Z")  # Hand the shared UART to the board console.
        self.uart.flush()

    def _restart(self, original):
        self.active = False
        self.uart.rts = True
        try:
            time.sleep(0.1)
        finally:
            self.uart.rts = False
        time.sleep(0.6)
        self.enter()
        # BL2 keeps its own vector until it has read the complete application.
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            # Sleeping in WFI is normal. Halt, lockup or a pending reset catch is not.
            if (
                self.read(VTOR) == original
                and not self.read(DHCSR) & ((1 << 17) | (1 << 19))
                and not self.read(DEMCR) & 1
            ):
                print(f"Reset complete · original VTOR={original:#010x}", flush=True)
                return
            time.sleep(0.05)
        raise ConfigError("original boot vector or normal CPU state not observed after reset")

    def _recover(self, original, demcr):
        try:
            if not self.active:
                self.enter()
            if self.read(DEMCR) & 1:
                self._put(DEMCR, demcr)
            self.leave()
        except (OSError, ConfigError) as exc:
            # A partial frame can leave the link unusable. RTS is independent of the parser.
            print(
                f"SF32LB57 debug cleanup failed ({exc}), attempting hardware reset", file=sys.stderr
            )
        finally:
            self._restart(original)

    @contextmanager
    def ram_session(self):
        original = self.identify()
        demcr = self.read(DEMCR)
        if demcr & 1 or self.read(DHCSR) & 0x20003:
            raise ConfigError("another debugger or reset catch is active")
        # Firmware in NOR can keep its vectors in SRAM. An application loaded by this
        # tool uses CODE and would not come back after the reset.
        if original == CODE:
            raise ConfigError("refusing to replace an existing SRAM application")
        try:
            self._halt_in_rom(demcr)
            yield
        finally:
            cause = sys.exception()
            try:
                self._recover(original, demcr)
            except (OSError, ConfigError) as exc:
                self.active = False
                reason = f"{cause or 'interrupted'}. " if cause is not None else ""
                raise ConfigError(
                    f"{reason}Could not verify board recovery ({exc}). "
                    "Reconnect the board, press RESET and check the boot address with probe."
                ) from exc
