"""Exercise SF32LB57-LCD startup, board code and the pulse application from actual ARM bytes.

Model the UART and AW9523 at the controller boundary. Intercept task launch,
delay and the clock of the PSRAM. A register model stands in for the PSRAM on MPI1.
"""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_CODE,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

SRAM, VECTORS, IPC = 0x20000000, 0x20010000, 0x2007F800
MPI1, PSRAM = 0x50041000, 0x60000000
USART1, I2C1 = 0x50084000, 0x5009C000
TCR, SR, DBR = I2C1 + 4, I2C1 + 12, I2C1 + 16
LCR, WCR = I2C1 + 0x18, I2C1 + 0x1C


class Sf32lb57LcdTest(unittest.TestCase):
    def machine(self, product="sf32lb57_lcd"):
        files = runfiles.Create()
        group = "examples" if product == "minimal" else "tests/sram"
        base = f"{os.environ['TEST_WORKSPACE']}/{group}/{product}/firmware"
        firmware = Path(files.Rlocation(base + ".bin")).read_bytes()
        with Path(files.Rlocation(base + "_app.elf")).open("rb") as stream:
            table = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(SRAM, 0x80000)
        cpu.mem_write(SRAM, b"\xa5" * 0x80000)
        cpu.mem_write(VECTORS, firmware)
        for address in (0x50000000, 0x50003000, I2C1, 0xE000E000):
            cpu.mem_map(address, 4096)

        return cpu, firmware, symbols

    def test_part_only_entry_returns_without_board_io(self):
        cpu, firmware, symbols = self.machine("minimal")
        # No UART, I2C, GPIO or pad controller is available to this application.
        for address in (0x50000000, 0x50003000, I2C1):
            cpu.mem_unmap(address, 4096)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=1_000_000, count=30_000)
        self.assertEqual(cpu.mem_read(symbols["sf_exit_status"], 4), bytes(4))
        self.assertEqual(cpu.mem_read(IPC, 0x800), b"\xa5" * 0x800)

    def start_psram(self, kind, registers):
        """Start the PSRAM of a package type. registers maps a read command and address to a value."""
        cpu, firmware, symbols = self.machine("sf32lb57_lcd_psram")
        for address in (0x5000B000, 0x500CA000):
            cpu.mem_map(address, 4096)
        cpu.mem_map(PSRAM, 0x1000000)
        cpu.mem_write(0x5000B004, struct.pack("<I", 0xC2050C01 | kind << 12))
        # SA00..12 start with drive 2, Schmitt input type and pull-up.
        cpu.mem_write(0x50003000, struct.pack("<I", 0x4B03) * 13)
        mpi, commands = {}, []

        def read(_cpu, offset, _size, _data):
            if offset == 0x60:  # The clock phase is low from tap 20 to tap 59.
                return 0 if 20 <= mpi[0x58] >> 8 & 0xFF < 60 else 1 << 16
            return mpi.get(offset, 0)

        def write(_cpu, offset, _size, value, _data):
            mpi[offset] = value
            if offset == 0x14:
                mpi[0x10] = 0
            elif offset == 0x18:
                address, config = mpi[0x1C], mpi[0x28]
                writes = config >> 21 & 1
                commands.append(
                    (
                        value,
                        address,
                        config,
                        mpi[4 if config >> 18 & 1 else 0x20] if writes else None,
                    )
                )
                if not writes:
                    mpi[4] = registers.get((value, address), 0)
                mpi[0x10] = 1

        def intercept(core, _pc, _size, name):
            if name == "sf_mpu_init":
                core.emu_stop()
            core.reg_write(UC_ARM_REG_R0, 0)
            core.reg_write(UC_ARM_REG_PC, core.reg_read(UC_ARM_REG_LR))

        cpu.mmio_map(MPI1, 4096, read, None, write, None)
        for name in ("sf_clock_acquire", "sf_clock_wait_us", "sf_mpu_init"):
            pc = symbols[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, intercept, name, begin=pc, end=pc)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=200_000)
        failed = cpu.mem_read(symbols["sf_exit_status"], 4) == struct.pack("<I", 8)
        pads = struct.unpack("<13I", cpu.mem_read(0x50003000, 52))
        return not failed, pads, mpi, commands

    def test_package_id_selects_the_psram(self):
        def config(alternate, dummy, data=7, write=0):
            return 0xFF | alternate << 8 | dummy << 13 | data << 18 | write << 21

        # Pull-down on DQ and DQS, none on CS and CLK. Open pads keep all but the drive.
        dq, control, keep = 0x2D00, 0x2C00, 0x2B03
        with self.subTest("Xccela"):
            ready, pads, mpi, commands = self.start_psram(0, {(0x40, 1): 0x8D, (0x40, 2): 0xDD})
            self.assertTrue(ready)
            self.assertEqual(
                pads,
                (keep, *[dq | 1] * 4, *[dq | 3] * 5, keep, control | 3, control | 3),
            )
            mode = config(0, 0, write=1)
            self.assertEqual(
                commands,
                [
                    (0xFF, 0, config(0xF, 0, data=0, write=1), 0xFF),  # Alternate bytes, no data.
                    (0xC0, 8, mode, 0x03),
                    (0xC0, 0, mode, 0x2D),
                    (0xC0, 4, mode, 0xC0),
                    (0x40, 1, config(0, 5), None),
                    (0x40, 2, config(0, 5), None),
                ],
            )
            self.assertEqual(mpi[0x08] >> 4 & 3, 0)
            self.assertEqual((mpi[0x48], mpi[0x50]), (config(0, 11), config(0, 5)))
            self.assertEqual(mpi[0x40] & 0xFFFF, 0x8000)
            self.assertEqual(mpi[0x58], 15 << 8 | 20)
        with self.subTest("HyperBus"):
            identity = {(0xE0, 0x10000): 0x148F, (0xC0, 0): 0x860D}
            ready, pads, mpi, commands = self.start_psram(1, identity)
            self.assertTrue(ready)
            self.assertEqual(
                pads,
                (keep, *[dq | 1] * 4, control | 1, keep, control | 1, *[dq | 1] * 4, dq | 2),
            )
            self.assertEqual(
                commands,
                [
                    (0x60, 0x10000, config(7, 0, write=1), 0x148F),
                    (0xE0, 0x10000, config(7, 5), None),
                    (0xC0, 0, config(7, 5), None),
                ],
            )
            self.assertEqual(mpi[0x08] >> 4 & 3, 2)
            self.assertEqual((mpi[0x48], mpi[0x50]), (config(7, 5), config(7, 5)))
        with self.subTest("another density"):
            ready, _, mpi, _ = self.start_psram(0, {(0x40, 1): 0x8D, (0x40, 2): 0xD9})
            self.assertFalse(ready or mpi[0] & 1)
        with self.subTest("unknown type"):
            ready, pads, _, commands = self.start_psram(2, {})
            self.assertFalse(ready or commands)
            self.assertEqual(pads, (0x4B03,) * 13)

    def boot(self, fault=None, *, product="sf32lb57_lcd"):
        cpu, firmware, symbols = self.machine(product)
        serial = product == "sf32lb57_lcd"

        def put(addr, value):
            cpu.mem_write(addr, struct.pack("<I", value))

        def get(addr):
            return int.from_bytes(cpu.mem_read(addr, 4), "little")

        # Unicorn 2.1.4 can retain the Thumb IT state across a page boundary
        # when a write hook observes a conditional store. Model the UART as
        # MMIO so flag clearing runs without a memory hook on that store.
        uart = {
            0x00: 0x1000000D,
            0x04: 0,  # One stop bit, asynchronous mode.
            0x08: 0,
            0x0C: 48,
            0x1C: 0xEA,  # RXNE + TXE + TC and stale framing/overrun flags.
        }
        handshake = bytearray(b"ZxZ")  # Only the final Z is free of line errors.
        console = bytearray()

        def uart_read(_cpu, offset, size, _data):
            self.assertEqual(size, 4)
            if offset == 0x24:
                byte = handshake.pop(0)
                if not handshake:
                    uart[0x1C] &= ~0x20
                return byte
            return uart[offset]

        def uart_write(_cpu, offset, size, value, _data):
            self.assertEqual(size, 4)
            if offset == 0x28:
                console.append(value)
            else:
                # Only clearing the inherited line errors is allowed.
                self.assertEqual(offset, 0x20)
                self.assertEqual(value, 0x0A)
                uart[0x1C] &= ~value

        if serial:
            cpu.mmio_map(USART1, 4096, uart_read, None, uart_write, None)
        put(0x500030C0, 0x4800)
        put(0x500030C4, 0x4800)
        # Seed unrelated timing fields so an accidental whole-register write is visible.
        put(LCR, 0xA5A40000)
        put(WCR, 0x56789A00)
        put(I2C1 + 8, 0xFFFF)
        put(I2C1 + 0x24, 0 if fault == "bus" else 3)
        initial = {0x10: 0 if fault == "id" else 0x23, 3: 0x4F, 5: 0, 0x13: 0xFF}
        registers = initial.copy()
        delays, levels = [], []
        phase = "idle"
        index = None
        enabled = 0

        def io_write(_cpu, _op, address, size, value, _data):
            nonlocal phase, index, enabled
            self.assertEqual(size, 4)
            if address == 0x50000010:
                # ESR1 is write-one-to-set. Pin routing and I2C1 enable separate clocks.
                enabled |= value
            elif address == 0x50000018:
                self.assertEqual(value, 1 << 27)
                self.assertTrue(enabled & value)
                enabled &= ~value
            elif address == 0x50000000:  # Reset
                self.assertIn(value, (0, 1 << 27))
                self.assertTrue(enabled & (1 << 27))
            elif address in (0x500030C0, 0x500030C4):
                self.assertTrue(enabled & 4)
            elif address == I2C1:
                self.assertTrue(enabled & 0x08000000)
                self.assertEqual((get(0x500030C0), get(0x500030C4)), (0x4F10, 0x4F11))
            elif address == SR:
                self.assertEqual(value, 0xDCE0)  # W1C before every byte.
            elif address == TCR:
                # The host writes DBR before starting each TX transfer.
                byte = get(DBR)
                if value == 16:
                    phase = "aborted"
                    return
                if fault == "nack":
                    put(SR, 0x42)
                    return
                if value == 3:  # START, or repeated START for one register read.
                    self.assertIn(phase, ("idle", "indexed"))
                    self.assertEqual(byte, 0xB2 if phase == "idle" else 0xB3)
                    phase = "addressed" if phase == "idle" else "reading"
                elif value == 1:
                    self.assertEqual(phase, "addressed")
                    phase, index = "indexed", byte
                elif value == 5:  # TX + STOP
                    self.assertEqual(phase, "indexed")
                    self.assertIn(index, (3, 5, 0x13))
                    self.assertFalse((byte ^ registers[index]) & ~0x0E)
                    registers[index] = byte
                    if index == 3:
                        levels.append(byte)
                    phase = "idle"
                else:  # RX + NACK + STOP
                    self.assertEqual(value, 13)
                    self.assertEqual(phase, "reading")
                    if index == 1:
                        put(DBR, registers[3] | (8 if fault == "stuck" else 0))
                    else:
                        put(DBR, registers[index])
                    phase = "idle"
                put(SR, 0x80 if value == 13 else 0x40)
            else:
                self.assertIn(address, (I2C1 + 8, DBR, LCR, WCR))

        def enter_application(core, _address, _size, _data):
            core.reg_write(UC_ARM_REG_PC, core.reg_read(UC_ARM_REG_R0))

        def record_delay(core, _address, _size, _data):
            delays.append(core.reg_read(UC_ARM_REG_R0))
            core.reg_write(UC_ARM_REG_PC, core.reg_read(UC_ARM_REG_LR))

        for symbol, hook in (
            ("sf_runtime_start", enter_application),
            ("sf_sleep_ms", record_delay),
        ):
            pc = symbols[symbol] & ~1
            cpu.hook_add(UC_HOOK_CODE, hook, begin=pc, end=pc)
        cpu.hook_add(UC_HOOK_MEM_WRITE, io_write, begin=0x50000000, end=USART1 - 1)
        cpu.hook_add(UC_HOOK_MEM_WRITE, io_write, begin=USART1 + 4096, end=0x5009CFFF)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=2_000_000, count=500_000)
        self.assertEqual(get(0xE000ED08), VECTORS)
        self.assertEqual(cpu.mem_read(SRAM, 0x10000), b"\xa5" * 0x10000)
        self.assertEqual(cpu.mem_read(IPC, 0x800), b"\xa5" * 0x800)
        if serial:
            self.assertFalse(handshake)
            self.assertEqual(uart[0x1C], 0xC0)
        self.assertEqual((get(0x500030C0), get(0x500030C4)), (0x4F10, 0x4F11))
        # Failed initialization and an explicit bus close both clear CR.IUE (bit 2).
        self.assertEqual(enabled, 12 if serial else 4)  # Pinmux and the console on USART1.
        self.assertEqual((get(I2C1), get(I2C1 + 8)), (9, 0))
        self.assertEqual(get(LCR), 0xA5A40000 | (237 << 9) | 0x1FF)
        self.assertEqual(get(WCR), 0x56789A00 | 115)
        self.assertEqual(phase, "aborted" if fault == "nack" else "idle")
        self.assertEqual(registers, initial)
        status = get(symbols["sf_exit_status"])
        count = get(symbols["sf_verified_edges"]) if serial else None
        return status, count, levels, delays, console.decode("ascii").splitlines()

    def test_application_owns_rgb_without_a_uart_or_runner(self):
        status, count, levels, delays, lines = self.boot(product="sf32lb57_lcd_rgb")
        self.assertEqual((status, count, levels, delays, lines), (0, None, [0x4B, 0x4F], [500], []))
        for fault in ("bus", "id", "nack"):
            with self.subTest(fault=fault):
                status, _, levels, delays, lines = self.boot(fault, product="sf32lb57_lcd_rgb")
                self.assertNotEqual(status, 0)
                self.assertEqual((levels, delays, lines), ([], [], []))

    def test_active_low_rgb_and_console(self):
        status, count, levels, delays, lines = self.boot()
        self.assertEqual((status, count), (0, 12))
        self.assertEqual(levels, [0x47, 0x4F] * 2 + [0x4B, 0x4F] * 2 + [0x4D, 0x4F] * 2)
        self.assertEqual(delays, [200] * 12)
        trace = [f"P{pin}={value}" for pin in (3, 2, 1) for value in (1, 0, 1, 0)]
        self.assertEqual(lines, ["SF32LB57-LCD START", "AW9523 ID=23", *trace, "SF32LB57-LCD PASS"])

    def test_bus_probe_and_stuck_pin_faults(self):
        for fault, code in (("bus", 3), ("nack", 4), ("id", 4), ("stuck", 1)):
            with self.subTest(fault=fault):
                status, count, levels, delays, lines = self.boot(fault)
                self.assertEqual((status, count, delays), (code, 0, []))
                self.assertEqual(levels, [0x47, 0x4F] if fault == "stuck" else [])
                self.assertEqual(lines[-1], "SF32LB57-LCD FAIL")


if __name__ == "__main__":
    unittest.main()
