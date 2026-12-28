"""Exercise four concurrent I²C controllers, real IRQ vectors and wire sequences."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import (
    UC_ARM_REG_IPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_PRIMASK,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

RAM, RCC, I2C1 = 0x20000000, 0x50000000, 0x5009C000
ISER, ICER, ICPR = 0xE000E100, 0xE000E180, 0xE000E280
IRQS = (61, 76, 93, 78)
GATES = ((8, 27), (8, 28), (12, 8), (12, 25))
CR, TCR, IER, SR, DBR, LCR, BMR = 0, 4, 8, 12, 16, 24, 36
TE, RF, MSD, ALD = 0x40, 0x80, 0x1000, 0x20


class I2cAsyncTest(unittest.TestCase):
    def word(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def write_word(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value))

    def nvic_read(self, cpu, op, address, size, value, context):
        self.write_word(address, self.enabled >> (8 * (address - ISER)) & 0xFFFFFFFF)

    def nvic_write(self, cpu, op, address, size, value, context):
        bank = address & ~15
        bits = value << (8 * (address - bank))
        if bank == ISER:
            self.enabled |= bits
        elif bank == ICER:
            self.enabled &= ~bits
        elif bank == ICPR:
            self.cleared |= bits

    def gate(self, cpu, op, address, size, value, context):
        enable = address < RCC + 0x18
        enr = address - (8 if enable else 16)
        old = self.word(enr)
        self.write_word(enr, old | value if enable else old & ~value)

    def registers(self, port):
        enr, bit = GATES[port]
        self.assertTrue(self.word(RCC + enr) & (1 << bit), "clock-gated register access")
        return self.regs[port]

    def read(self, cpu, offset, size, port):
        regs = self.registers(port)
        if offset == SR and port in self.stopping:
            self.stopping.remove(port)
            return 12
        return regs.get(offset, 0)

    def write(self, cpu, offset, size, value, port):
        regs = self.registers(port)
        if offset == SR:
            regs[SR] &= ~value  # W1C
            return
        regs[offset] = value
        if offset == DBR:
            self.staged[port] = value
        if offset != TCR:
            return
        rate = {57: 400, 237: 100}[regs[LCR] >> 9]
        data, self.staged[port] = self.staged[port], None
        self.trace[port].append((rate, value, data))
        if value == 16:  # MA
            self.assertEqual(regs[IER], 0)
            self.assertFalse(regs[SR] & ALD)
            if regs[SR] == 12:  # Cancellation while the byte is still in flight
                self.stopping.add(port)
            regs[SR] = 0
        elif regs[IER]:
            self.assertEqual(regs[CR], 0x10D)  # MSDE
            self.assertTrue(regs[IER] & (TE if data is not None else RF))
            self.assertFalse(regs[SR] & (TE | RF | MSD))
            regs[SR] = 12  # unit and bus busy
        else:
            self.assertEqual(regs[CR], 13)
            regs[SR] = TE  # polling recovery probe

    def deliver(self):
        cpu = self.cpu
        port = cpu.reg_read(UC_ARM_REG_R0)
        status = cpu.reg_read(UC_ARM_REG_R1)
        irq = IRQS[port]
        regs = self.regs[port]
        if status:
            self.assertTrue(self.enabled & (1 << irq))
            self.assertTrue(self.cleared & (1 << irq))
            self.assertTrue(regs[IER] & status)
            self.assertEqual(cpu.mem_read(0xE000E400 + irq, 1), b"\xa0")
            if status & (MSD | ALD):
                regs[SR] = 0
            regs[SR] |= status
            if status & RF:
                regs[DBR] = cpu.reg_read(UC_ARM_REG_R2)
        # A zero status deliberately enters a spurious or stale vector.
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PRIMASK), 0)
        saved = cpu.context_save()
        end = RAM + 0xFFFC
        vector = irq + 16
        cpu.reg_write(UC_ARM_REG_IPSR, vector)
        cpu.reg_write(UC_ARM_REG_LR, end | 1)
        cpu.emu_start(self.word(self.vectors + 4 * vector), end, count=5000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), end)
        cpu.context_restore(saved)
        if not regs[IER]:
            self.assertFalse(self.enabled & (1 << irq))
            self.cleared &= ~(1 << irq)

    def boot(self, family):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/i2c_async/{family}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            self.vectors = elf.get_section_by_name(".text")["sh_addr"]
            symbols = elf.get_section_by_name(".symtab")
            result = symbols.get_symbol_by_name("sf_exit_status")[0]["st_value"]
            marker = symbols.get_symbol_by_name("deliver")[0]["st_value"] & ~1

        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(self.vectors, image)
        cpu.mem_map(RCC, 4096)
        cpu.mem_map(0xE000E000, 4096)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.gate, begin=RCC + 0x10, end=RCC + 0x1F)
        cpu.hook_add(UC_HOOK_MEM_READ, self.nvic_read, begin=ISER, end=ISER + 15)
        for bank in (ISER, ICER, ICPR):
            cpu.hook_add(UC_HOOK_MEM_WRITE, self.nvic_write, begin=bank, end=bank + 15)
        self.enabled = self.cleared = 0
        self.regs = [{BMR: 3, SR: 0} for _ in IRQS]
        self.trace = [[] for _ in IRQS]
        self.staged = [None] * 4
        self.stopping = set()
        for port in range(4):
            cpu.mmio_map(I2C1 + 4096 * port, 4096, self.read, port, self.write, port)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        for _ in range(150):
            cpu.emu_start(pc, marker, count=100000)
            if cpu.reg_read(UC_ARM_REG_PC) != marker:
                break
            self.deliver()
            pc = cpu.reg_read(UC_ARM_REG_LR)
        else:
            self.fail("too many interrupts")
        self.assertEqual(self.word(result), 0, "firmware returned a failing line from main.c")
        self.assertEqual(self.enabled, 0)
        self.assertFalse(self.stopping)
        for port, trace in enumerate(self.trace):
            self.assertEqual(trace, self.expected((0x44 + port) << 1))

    @staticmethod
    def expected(address):
        # (rate in kHz, TCR command, staged TX byte or None for receive/abort)
        return [
            (400, 3, address),
            (400, 1, 0x70),
            (400, 1, 0x80),
            (400, 3, address | 1),
            (400, 1, None),
            (400, 13, None),
            (100, 3, 0xAB),
            (100, 13, None),  # Read
            (100, 3, 0xAA),
            (100, 5, 0x34),  # Write
            (100, 3, 0xAB),
            (100, 16, None),  # Address NACK
            (100, 3, 0xAA),
            (100, 5, 0x34),
            (100, 16, None),  # Data NACK
            (100, 3, 0xAA),  # Arbitration lost, no forced STOP
            (100, 3, 0xAB),
            (100, 13, None),
            (100, 16, None),  # Overflow
            (100, 3, 0xAB),
            (100, 13, None),
            (100, 16, None),  # Cancellation
            (100, 3, 0xAA),
            (100, 5, 0x34),  # Polling after cancel
            (100, 3, 0xAB),
            (100, 16, None),  # Cancel and close
        ]

    def test_controllers(self):
        for family in ("sf32lb52", "sf32lb57"):
            with self.subTest(family=family):
                self.boot(family)


if __name__ == "__main__":
    unittest.main()
