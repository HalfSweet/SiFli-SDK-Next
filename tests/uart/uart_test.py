"""Boot the same UART application on SF52 and SF57 with independent MMIO endpoints."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (
    UC_ARM_REG_IPSR,
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_PRIMASK,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

SRAM, RCC, USART1 = 0x20000000, 0x50000000, 0x50084000
CR1, CR2, CR3, BRR, ISR, RDR, TDR, MISCR = 0, 4, 8, 12, 28, 36, 40, 44
FRAME, OVER8 = 0x1000000D, 1 << 14
RXNE, TX_READY = 1 << 5, 0xC0


class UartTest(unittest.TestCase):
    def test_polling(self):
        for soc in ("sf32lb52", "sf32lb57"):
            with self.subTest(soc=soc):
                self.boot(soc)

    @staticmethod
    def machine(soc):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/uart/{soc}/firmware"
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            vectors = elf.get_section_by_name(".text")["sh_addr"]
            symbols = elf.get_section_by_name(".symtab")
            result = symbols.get_symbol_by_name("sf_exit_status")[0]["st_value"]
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(SRAM, 0x80000)
        cpu.mem_write(SRAM, b"\xa5" * 0x80000)
        cpu.mem_write(vectors, image)
        cpu.mem_map(RCC, 4096)
        cpu.mem_map(0xE000E000, 4096)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        return cpu, pc, result

    def boot(self, soc):
        cpu, pc, result = self.machine(soc)
        gates = [0, 0]
        saved = [
            {CR1: FRAME, CR2: 0, CR3: 0, BRR: 48, MISCR: 6},
            {CR1: 0, CR2: 0x1000, CR3: 0, BRR: 42, MISCR: 0xA0},
            {CR1: 0, CR2: 0, CR3: 4, BRR: 64, MISCR: 0xC0},
        ]
        regs = [state.copy() for state in saved]
        rx = [[0x80 + i, 0] for i in range(3)]
        tx = [bytearray() for _ in range(3)]
        rates = [[] for _ in range(3)]

        def clock(core, _op, address, size, value, _):
            self.assertEqual(size, 4)
            kind, bank = divmod((address - RCC) // 4, 2)
            if kind == 0:  # Reset. USART1 also serves the debug link.
                self.assertIn(value, (0, (1 << 12) if bank else (1 << 4)))
                return
            self.assertIn(kind, (2, 3))
            gates[bank] = gates[bank] | value if kind == 2 else gates[bank] & ~value

        def read(_cpu, offset, size, i):
            if offset == ISR:
                # The chip never sets TEACK or REACK.
                return TX_READY | (RXNE if rx[i] else 0)
            self.assertEqual(size, 4)
            if offset == RDR:
                return rx[i].pop(0)
            return regs[i][offset]

        def write(_cpu, offset, size, value, i):
            self.assertEqual(size, 4)
            self.assertTrue(gates[i // 2] & (1 << (3, 4, 12)[i]))
            if i == 0 and len(tx[i]) < 2:
                # Only the data register may change during the inherited exchange.
                self.assertEqual(offset, TDR)
            if offset == TDR:
                tx[i].append(value)
                return
            self.assertIn(offset, regs[i])
            if offset == BRR and regs[i][CR1] & 1:
                rates[i].append((regs[i][CR1], value, regs[i][MISCR]))
            regs[i][offset] = value

        cpu.hook_add(UC_HOOK_MEM_WRITE, clock, begin=RCC, end=RCC + 4095)
        for i in range(3):
            cpu.mmio_map(USART1 + i * 4096, 4096, read, i, write, i)
        cpu.emu_start(pc, 0, timeout=3_000_000, count=4_000_000)
        exit_code = int.from_bytes(cpu.mem_read(result, 4), "little")
        self.assertEqual(exit_code, 0, "firmware returns the failing tests/uart/main.c line")
        self.assertEqual(tx, [b"\x80\x00ok", b"\x81\x00", b"\x82\x00"])
        self.assertEqual(gates, [1 << 3, 0])  # The inherited USART1 stays on.
        self.assertEqual(rates[0], [(FRAME, 52, 6), (FRAME, 48, 6)])
        self.assertEqual(rates[1], [(FRAME, 416, 0xA6)])
        self.assertEqual(rates[2], [(FRAME | OVER8, 24, 0xC2)])
        self.assertEqual(regs, saved)

    def test_sf52_dma_duplex(self):
        cpu, pc, result = self.machine("dma")
        dma, uart = 0x50081000, USART1 + 0x2000
        ch1, ch5 = dma + 8, dma + 8 + 4 * 20
        cpu.mem_map(dma, 4096)
        cpu.mem_map(uart, 4096)

        def read(address):
            return int.from_bytes(cpu.mem_read(address, 4), "little")

        def write(address, value):
            cpu.mem_write(address, struct.pack("<I", value))

        def clear(_cpu, _op, _addr, _size, mask, _):
            # A global IFCR bit clears all four status bits for that channel.
            mask |= (mask & 0x11111111) * 15
            write(dma, read(dma) & ~mask)

        enabled = set()

        def nvic(_cpu, _op, address, _size, bits, _):
            enable = address < 0xE000E180
            bank = address - (0xE000E100 if enable else 0xE000E180)
            for bit in range(32):
                if bits & (1 << bit):
                    irq = bank * 8 + bit
                    if enable:
                        enabled.add(irq)
                    else:
                        enabled.remove(irq)

        def interrupt(irq):
            # Unicorn omits NVIC delivery. Invoke the actual vector with IPSR set
            # and resume the interrupted thread after all queued events.
            self.assertIn(irq, enabled)
            self.assertEqual(cpu.mem_read(0xE000E400 + irq, 1), b"\xa0")
            vector = 16 + irq
            stop = SRAM + 0x3FFF0
            thread = cpu.context_save()
            cpu.reg_write(UC_ARM_REG_IPSR, vector)
            cpu.reg_write(UC_ARM_REG_LR, stop | 1)
            cpu.emu_start(read(SRAM + 4 * vector), stop, count=5000)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), stop)
            cpu.context_restore(thread)

        cpu.hook_add(UC_HOOK_MEM_WRITE, clear, begin=dma + 4, end=dma + 4)
        cpu.hook_add(UC_HOOK_MEM_WRITE, nvic, begin=0xE000E100, end=0xE000E18C)
        write(uart + ISR, 0x80)  # TC remains clear after DMA completes.
        cpu.emu_start(pc, 0, count=100_000)
        self.assertFalse(cpu.reg_read(UC_ARM_REG_PRIMASK))
        self.assertEqual(enabled, {50, 54, 95})
        self.assertEqual(read(uart + CR3), 0xC1)
        self.assertEqual((read(dma + 0xA8), read(dma + 0xAC)), (27, 26))
        self.assertEqual((read(ch1), read(ch5)), (0x20AF, 0x9B))
        self.assertEqual((read(ch1 + 4), read(ch5 + 4)), (4, 3))
        self.assertEqual((read(ch1 + 8), read(ch5 + 8)), (uart + RDR, uart + TDR))
        rx, tx = read(ch1 + 12), read(ch5 + 12)
        self.assertEqual(cpu.mem_read(tx, 3), b"\x55\x00\xaa")

        cpu.mem_write(rx, b"\x01\x02")
        write(ch1 + 4, 2)
        write(dma, 4)  # Channel 1 half transfer.
        interrupt(50)
        write(ch5 + 4, 0)
        write(dma, 2 << 16)  # Channel 5 transfer complete.
        interrupt(54)
        self.assertEqual(read(uart + CR3), 0x41)  # RX still armed.
        interrupt(95)  # Spurious interrupt before the last stop bit.
        self.assertTrue(read(uart + CR1) & 0x40)
        write(uart + ISR, TX_READY)
        interrupt(95)
        self.assertFalse(read(uart + CR1) & 0x40)
        self.assertEqual(enabled, {50, 95})

        cpu.mem_write(rx + 2, b"\x03\x04")
        write(ch1 + 4, 4)
        write(dma, 2)  # Circular channel reload.
        interrupt(50)
        cpu.emu_start(cpu.reg_read(UC_ARM_REG_PC) | 1, 0, count=100_000)
        self.assertEqual(read(result), 0, "firmware returns the failing tests/uart/dma/main.c line")
        self.assertFalse(enabled)
        self.assertEqual(read(uart + CR3), 0)
        self.assertEqual((read(ch1) | read(ch5)) & 0x2F, 0)


if __name__ == "__main__":
    unittest.main()
