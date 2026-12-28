"""Exercise both SF32LB52 SPI controllers with the linked DMA and IRQ adapters."""

import os
import struct
import unittest
from pathlib import Path

import unicorn.arm_const as arm
from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_BLOCK,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)

RAM = 0x20000000
RCC = 0x50000000
ENR1, ESR1, ECR1 = RCC + 8, RCC + 16, RCC + 24
SPI1, SPI2 = 0x50095000, 0x50096000
GATE1, GATE2 = 1 << 20, 1 << 21
FIFO, INTE, DATA, STATUS, CLK_CTRL = 4, 8, 0x10, 0x14, 0x3C
TNF, RNE = 1 << 6, 1 << 14
SSE, LBM, SSP_EN = 1, 1 << 12, 1 << 8
DMA = 0x50081000
RX, TX = DMA + 8, DMA + 8 + 20 * 4  # Channels 1 and 5
RX_IRQ, TX_IRQ, SPI2_IRQ = 50, 54, 75
TC, HT, ROR = 2, 4, 1 << 20
STOP = RAM + 0x3FFF0


def put(cpu, addr, value):
    cpu.mem_write(addr, struct.pack("<I", value))


def get(cpu, addr):
    return int.from_bytes(cpu.mem_read(addr, 4), "little")


class Spi52Test(unittest.TestCase):
    def boot(self, overrun=False):
        key = f"{os.environ['TEST_WORKSPACE']}/tests/spi52/firmware"
        files = runfiles.Create()
        firmware = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            status = symbols.get_symbol_by_name("sf_exit_status")[0]["st_value"]
            for number, irq in ((1, 60), (2, 75)):
                handler = symbols.get_symbol_by_name(f"SPI{number}_IRQHandler")[0]
                self.assertEqual(handler["st_info"]["bind"], "STB_GLOBAL")
                vector = struct.unpack_from("<I", firmware, 4 * (16 + irq))[0]
                self.assertEqual(vector, handler["st_value"] | 1)

        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        for base in (RCC, SPI1, SPI2, DMA, 0xE000E000):
            cpu.mem_map(base, 4096)

        frames = []
        resets = []
        dma_transfers = []
        pending = []
        enabled = 0
        status_reg = {SPI1: TNF, SPI2: TNF}

        def rcc_write(_cpu, _access, addr, _size, value, _ctx):
            if addr == ESR1:
                put(cpu, ENR1, get(cpu, ENR1) | value)
            elif addr == ECR1:
                put(cpu, ENR1, get(cpu, ENR1) & ~value)
            elif addr == RCC and value:
                resets.append(value)

        def check_clock(base):
            mode, divider = (0, 48) if base == SPI1 else (3, 10)
            self.assertEqual(get(cpu, base), SSE | LBM | (7 << 5) | (mode << 10))
            self.assertEqual(get(cpu, base + CLK_CTRL), SSP_EN | divider)

        def transmit(_cpu, _access, addr, _size, value, _ctx):
            base = addr - DATA
            check_clock(base)
            self.assertEqual(status_reg[base], TNF)
            frames.append((base, value, get(cpu, ENR1)))
            status_reg[base] |= RNE

        def consume(_cpu, _access, addr, _size, _value, _ctx):
            status_reg[addr - DATA] &= ~RNE

        def read_status(_cpu, _access, addr, _size, _value, _ctx):
            put(cpu, addr, status_reg[addr - STATUS])

        def clear_status(_cpu, _access, addr, _size, value, _ctx):
            status_reg[addr - STATUS] &= ~value

        def clear_flags(_cpu, _access, _addr, _size, value, _ctx):
            mask = value | ((value & 0x11111111) * 15)
            put(cpu, DMA, get(cpu, DMA) & ~mask)

        def requests(_cpu, _access, addr, _size, value, _ctx):
            if not value:
                return
            # The peripheral can clock bytes only after both channels are armed.
            base = addr - FIFO
            check_clock(base)
            self.assertEqual(value, (1 << 17) | (3 << 10))
            request = 29 if base == SPI1 else 31
            self.assertEqual(get(cpu, DMA + 0xA8) & 63, request)
            self.assertEqual(get(cpu, DMA + 0xAC) & 63, request - 1)
            rx, size, peripheral, dst = struct.unpack("<4I", cpu.mem_read(RX, 16))
            tx, count, target, src = struct.unpack("<4I", cpu.mem_read(TX, 16))
            self.assertEqual((count, target, peripheral), (size, base + DATA, base + DATA))
            self.assertEqual(rx, (tx & ~0x10) | 0x2000)
            self.assertIn(tx, (0x9B, 0xBF))  # One transfer, circular
            dma_transfers.append((base, tx))
            if not enabled & 1 << TX_IRQ:
                cpu.mem_write(dst, bytes(cpu.mem_read(src, size)))
                put(cpu, RX + 4, 0)
                put(cpu, TX + 4, 0)
                put(cpu, DMA, TC | (TC << 16))
                return
            self.assertEqual(get(cpu, base + INTE), 1 << 6)
            self.assertEqual(size, 4)
            if overrun and base == SPI2 and tx == 0xBF:
                status_reg[base] |= ROR
                pending.append((SPI2_IRQ, 0))
                return
            for flag in (HT, TC, HT, TC) if tx == 0xBF else (TC,):
                pending.extend(((TX_IRQ, flag), (RX_IRQ, flag)))

        def irq_enable(_cpu, _access, addr, _size, value, _ctx):
            nonlocal enabled
            mask = value << (8 * (addr & 0x7F))
            enabled = enabled & ~mask if addr & 0x80 else enabled | mask

        def pause_for_irq(_cpu, *_args):
            if (
                pending
                and not cpu.reg_read(arm.UC_ARM_REG_PRIMASK)
                and not cpu.reg_read(arm.UC_ARM_REG_IPSR)
            ):
                cpu.emu_stop()

        def deliver(irq, flag):
            # Unicorn has no NVIC. Enter the linked vector and resume its interrupted thread.
            self.assertTrue(enabled & (1 << irq))
            if irq != SPI2_IRQ:
                ring = bool(get(cpu, TX) & 0x20)
                length = 2 if ring else 4
                offset = 2 if ring and flag == TC else 0
                if irq == RX_IRQ:
                    dst = get(cpu, RX + 12) + offset
                    src = get(cpu, TX + 12) + offset
                    cpu.mem_write(dst, bytes(cpu.mem_read(src, length)))
                put(cpu, DMA, flag << (16 if irq == TX_IRQ else 0))
            self.assertEqual(cpu.mem_read(0xE000E400 + irq, 1), b"\xa0")
            saved = cpu.context_save()
            cpu.reg_write(arm.UC_ARM_REG_IPSR, irq + 16)
            cpu.reg_write(arm.UC_ARM_REG_LR, STOP | 1)
            cpu.emu_start(get(cpu, RAM + 4 * (16 + irq)), STOP, count=5000)
            self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_PC), STOP)
            self.assertEqual(get(cpu, DMA), 0)
            if irq == SPI2_IRQ:
                # Overrun cancels both channels before the application can call stop.
                self.assertEqual(get(cpu, SPI2 + FIFO), 0)
                self.assertEqual((get(cpu, RX) | get(cpu, TX)) & 0x2F, 0)
            cpu.context_restore(saved)

        cpu.hook_add(UC_HOOK_MEM_WRITE, rcc_write, begin=RCC, end=ECR1)
        for base in (SPI1, SPI2):
            cpu.hook_add(UC_HOOK_MEM_READ, read_status, begin=base + STATUS, end=base + STATUS)
            cpu.hook_add(UC_HOOK_MEM_WRITE, clear_status, begin=base + STATUS, end=base + STATUS)
            cpu.hook_add(UC_HOOK_MEM_WRITE, requests, begin=base + FIFO, end=base + FIFO)
            cpu.hook_add(UC_HOOK_MEM_WRITE, transmit, begin=base + DATA, end=base + DATA)
            cpu.hook_add(UC_HOOK_MEM_READ, consume, begin=base + DATA, end=base + DATA)
        cpu.hook_add(UC_HOOK_MEM_WRITE, clear_flags, begin=DMA + 4, end=DMA + 4)
        cpu.hook_add(UC_HOOK_MEM_WRITE, irq_enable, begin=0xE000E100, end=0xE000E18C)
        cpu.hook_add(UC_HOOK_BLOCK, pause_for_irq)
        cpu.mem_write(RAM, firmware)
        sp, pc = struct.unpack_from("<II", firmware)
        cpu.reg_write(arm.UC_ARM_REG_SP, sp)
        # One TX and one RX interrupt per one-shot or ring boundary.
        for _ in range(2 * (1 + 4) * 2 + 1):
            cpu.emu_start(pc, 0, timeout=2_000_000, count=200_000)
            if not pending:
                break
            deliver(*pending.pop(0))
            pc = cpu.reg_read(arm.UC_ARM_REG_PC) | 1
        else:
            self.fail("Unexpected additional IRQ")
        self.assertEqual(enabled, 0)
        expected = [(base, mode) for base in (SPI1, SPI2) for mode in (0x9B, 0x9B, 0xBF)]
        self.assertEqual(dma_transfers, expected)
        self.assertEqual(get(cpu, ENR1), 1)  # DMAC1
        for base in (SPI1, SPI2):
            self.assertEqual(get(cpu, base + FIFO), 0)
        for channel in (RX, TX):
            self.assertEqual(get(cpu, channel) & 0x2F, 0)
        self.assertEqual(get(cpu, SPI1) & SSE, 0)
        self.assertEqual(get(cpu, SPI2) & SSE, 0)
        self.assertEqual(get(cpu, SPI1 + CLK_CTRL) & SSP_EN, 0)
        self.assertEqual(get(cpu, SPI2 + CLK_CTRL) & SSP_EN, 0)
        return get(cpu, status), resets, frames

    def test_independent_mode_clock_and_lifetime(self):
        status, resets, frames = self.boot()
        self.assertEqual(status, 0)
        # Each DMA bus is reset when opened and again when the ring is stopped.
        self.assertEqual(resets, [GATE1, GATE2, GATE1, GATE1, GATE2, GATE2])
        self.assertEqual(
            frames,
            [
                (SPI1, 0x57, GATE1 | GATE2),
                (SPI1, 0xA8, GATE1 | GATE2),
                (SPI2, 0x52, GATE1 | GATE2),
                (SPI2, 0xAD, GATE1 | GATE2),
                (SPI2, 0xA5, GATE2),
                (SPI2, 0x5A, GATE2),
            ],
        )

    def test_spi2_overrun_stops_both_dma_channels(self):
        status, resets, _ = self.boot(overrun=True)
        self.assertEqual(status, 5)
        self.assertEqual(resets[-1], GATE2)


if __name__ == "__main__":
    unittest.main()
