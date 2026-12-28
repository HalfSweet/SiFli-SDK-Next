"""Store data and update slots on emulated NOR with the example's real BL2 and XIP application."""

import io
import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_CODE,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_PC,
    UC_ARM_REG_PRIMASK,
    UC_ARM_REG_R0,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

NOR, SRAM, UART, MPI = 0x12000000, 0x20000000, 0x50084000, 0x50042000
RCC, AON = 0x50000000, 0x500C0000
SLOT_A, SLOT_B, RECORDS, SETTINGS, SECTOR = 0x20000, 0x720000, 0xE20000, 0xE22000, 4096
DR, SR, SCR, CMDR, AR, DLR, CCR = 0x04, 0x10, 0x14, 0x18, 0x1C, 0x24, 0x28
START, END, OFFSET = 0x74, 0x78, 0x7C  # Address alias.
# Single-line commands and CCR1 settings from flash_table.c in SiFli-SDK.
WREN, RDSR, PP, SE, READ = 0x06, 0x05, 0x02, 0x20, 0x0B
MODES = {WREN: 1, RDSR: 0x40001, PP: 0x240089, SE: 0x89, READ: 0x50089}


def artifact(name):
    key = f"{os.environ['TEST_WORKSPACE']}/examples/sf32lb57_lcd_storage/{name}"
    return Path(runfiles.Create().Rlocation(key)).read_bytes()


class Board:
    """The NOR content outlives each reset. The CPU sees one slot through the MPI2 alias.

    No access is allowed while a command runs or while the alias differs from the one that
    BL2 selected. The running slot and the boot files are never written.
    """

    def __init__(self):
        self.nor = bytearray(b"\xff" * (16 << 20))
        files = ((0, "ftab"), (0x10000, "bootloader"), (SLOT_A, "app"), (RECORDS, "otadata"))
        for at, name in files:
            raw = artifact(name + ".bin")
            self.nor[at : at + len(raw)] = raw
        elf = ELFFile(io.BytesIO(artifact("firmware_app.elf"))).get_section_by_name(".symtab")
        self.symbols = {s.name: s["st_value"] & ~1 for s in elf.iter_symbols()}

    def reg(self, offset):
        return struct.unpack("<I", self.cpu.mem_read(MPI + offset, 4))[0]

    def fetch(self, cpu, *_):
        if self.running is None and cpu.reg_read(UC_ARM_REG_PC) < SRAM:
            self.running = self.alias  # BL2 has branched to the application.
        if self.busy or self.running not in (None, self.alias):
            self.fault = self.fault or f"NOR access at {cpu.reg_read(UC_ARM_REG_PC):#x}"
            cpu.emu_stop()

    def data(self, cpu, *_):
        cpu.mem_write(MPI + DR, bytes(self.rx[:4]).ljust(4, b"\0"))
        del self.rx[:4]

    def write(self, cpu, access, address, size, value, _):
        offset = address - MPI
        if offset == DR:
            self.tx += struct.pack("<I", value)
        elif offset == SCR and value & 1:
            cpu.mem_write(MPI + SR, bytes(4))
        elif offset == OFFSET:
            self.alias = value
            if value and (self.reg(START), self.reg(END)) != (SLOT_A, SLOT_B):
                self.fault = "alias outside slot A"
            if self.running is None:
                cpu.mem_write(NOR + SLOT_A, bytes(self.nor[SLOT_A + value : SLOT_B + value]))
        elif offset == CMDR:
            self.command(cpu, value, self.reg(AR), self.reg(DLR) + 1)
            cpu.mem_write(MPI + SR, struct.pack("<I", 1))

    def command(self, cpu, code, at, size):
        good = self.reg(CCR) == MODES[code] and cpu.reg_read(UC_ARM_REG_PRIMASK)
        good = good and (code == RDSR or not self.busy) and not self.alias
        if code == WREN:
            self.enabled = True
        elif code == RDSR:
            self.rx = bytearray([bool(self.busy)])
            self.busy = max(0, self.busy - 1)
        elif code == READ:
            self.rx = self.nor[at : at + size]
        else:
            if code == SE:
                size, data = SECTOR, b"\xff" * SECTOR
            else:
                old = self.nor[at : at + size]
                data = bytes(a & b for a, b in zip(old, self.tx, strict=True))
                good = good and at // 256 == (at + size - 1) // 256
            good = good and self.enabled and not at % (SECTOR if code == SE else 4)
            slot = SLOT_A + (self.running or 0)
            good = good and at >= SLOT_A and not slot <= at < slot + SLOT_B - SLOT_A
            self.enabled, self.busy = False, 3
            self.tx.clear()
            if len(self.changes) == self.cut:
                size //= 2
                cpu.emu_stop()
            self.changes.append((code, at))
            self.nor[at : at + size] = data[:size]
            if at >= SLOT_B or not self.running:
                cpu.mem_write(NOR + at, data[:size])
        if not good:
            self.fault = self.fault or f"NOR command {code:#x} at {at:#x}"
            cpu.emu_stop()

    def reset(self, stop="sf_runner_finish", cut=None):
        """Run from the ROM handoff to a function or to the power loss in one NOR operation.

        Return the console output.
        """
        self.busy, self.enabled, self.alias, self.running = 0, False, 0, None
        self.cut, self.changes = cut, []
        self.fault, self.tx, self.rx, log = "", bytearray(), bytearray(), bytearray()
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        for base, size in ((NOR, len(self.nor)), (SRAM, 0x80000), (UART, 4096), (MPI, 4096)):
            cpu.mem_map(base, size)
        cpu.mem_map(0xE000E000, 4096)
        # HXT48 feeds HCLK and is ready. DLL2 locks at once.
        for base in (RCC, 0x5000B000, AON, 0x500CA000):
            cpu.mem_map(base, 4096)
        for at, value in ((RCC + 0x20, 0x1001), (RCC + 0x30, 1 << 31), (AON + 8, 0xC0000007)):
            cpu.mem_write(at, struct.pack("<I", value))
        cpu.mem_write(NOR, bytes(self.nor))
        cpu.mem_write(SRAM + 0x20000, bytes(self.nor[0x10000:0x20000]))
        # The console is open at 1 Mbaud, as the ROM leaves it.
        for offset, value in ((0, 0x1000000D), (0x0C, 48), (0x1C, 0xE0)):
            cpu.mem_write(UART + offset, struct.pack("<I", value))
        nor = {"begin": NOR, "end": NOR + len(self.nor) - 1}
        for kind in (UC_HOOK_CODE, UC_HOOK_MEM_READ):
            cpu.hook_add(kind, self.fetch, **nor)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.write, begin=MPI, end=MPI + 0xFF)
        cpu.hook_add(UC_HOOK_MEM_READ, self.data, begin=MPI + DR, end=MPI + DR)
        cpu.hook_add(
            UC_HOOK_MEM_WRITE, lambda *a: log.append(a[4]), begin=UART + 0x28, end=UART + 0x28
        )
        at = self.symbols[stop]
        cpu.hook_add(UC_HOOK_CODE, lambda *a: a[0].emu_stop(), begin=at, end=at)
        stack, entry = struct.unpack("<II", cpu.mem_read(SRAM + 0x20000, 8))
        cpu.reg_write(UC_ARM_REG_SP, stack)
        cpu.emu_start(entry, 0, timeout=60_000_000, count=60_000_000)
        if cpu.reg_read(UC_ARM_REG_PC) == at:
            log += b"status %d" % cpu.reg_read(UC_ARM_REG_R0)
        return self.fault or log.decode()


class StorageTest(unittest.TestCase):
    def setUp(self):
        self.board = Board()

    def test_confirmed_update_stays_selected(self):
        self.assertIn("Boot 1, slot 0, stable\r\nstatus 0", self.board.reset())
        self.assertIn("Boot 2, slot 1, trial\r\nstatus 0", self.board.reset())
        # Both slots hold the same image. Without slot A only the alias can start it.
        self.board.nor[SLOT_A:SLOT_B] = b"\xff" * (SLOT_B - SLOT_A)
        self.assertIn("Boot 3, slot 1, stable\r\nstatus 0", self.board.reset())

    def test_unconfirmed_update_rolls_back(self):
        self.board.reset()
        self.assertIn("Boot 2, slot 1, trial", self.board.reset(stop="sf_ota_confirm"))
        self.assertIn("Boot 3, slot 0, rolled back", self.board.reset())

    def test_damaged_slots_are_not_started(self):
        self.board.reset()
        self.board.nor[SLOT_B + 5000] ^= 1
        self.assertIn("Boot 2, slot 0, rolled back", self.board.reset())
        self.board.nor[SLOT_A + 5000] ^= 1
        self.assertIn("BL2 INVALID APP", self.board.reset())
        self.assertIsNone(self.board.running)

    def test_power_loss_keeps_an_application(self):
        """Interrupt the decisive operations in both directions. ota_test covers all of them."""
        board = self.board
        for slot in (0, 1):
            before = bytes(board.nor)
            self.assertIn(f"Boot 1, slot {slot}, stable\r\nstatus 0", board.reset())
            installed = bytes(board.nor)
            changes = [at for _, at in board.changes]
            slots = [i for i, at in enumerate(changes) if at < RECORDS]
            records = [i for i, at in enumerate(changes) if RECORDS <= at < SETTINGS]
            # The last case interrupts BL2 while it marks the update as tried.
            cases = [(before, cut) for cut in (slots[0], slots[-1], *records)] + [(installed, 0)]
            for image, cut in cases:
                board.nor[:] = image
                board.reset(cut=cut)
                with self.subTest(slot=slot, change=board.changes[-1]):
                    self.assertRegex(board.reset(), rf"Boot \d, slot {slot}, .*\r\nstatus 0")
            board.nor[:] = installed
            self.assertIn(f"Boot 2, slot {slot ^ 1}, trial\r\nstatus 0", board.reset())
            board.nor[SETTINGS : SETTINGS + 4 * SECTOR] = b"\xff" * (4 * SECTOR)


if __name__ == "__main__":
    unittest.main()
