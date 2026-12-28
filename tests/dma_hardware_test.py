"""Run the Nano DMA example and exercise both linked HCPU adapters on Cortex-M33."""

import json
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

SRAM, NOR, DMA, SYSTICK = 0x20000000, 0x12000000, 0x50081000, 0xE000E010
IFCR, CSELR1 = DMA + 4, DMA + 0xA8
STOP = 0x2003FFF0
TC, HT, TE = 2, 4, 8
WAIT, ONCE, RING = 0, 1, 2
IRQ1 = 50
ISER = 0xE000E104


def read(cpu, addr):
    return int.from_bytes(cpu.mem_read(addr, 4), "little")


def write(cpu, addr, value):
    cpu.mem_write(addr, struct.pack("<I", value))


def ccr(channel):
    return DMA + 8 + 20 * (channel - 1)


def clear_flags(cpu, _op, _addr, _size, mask, _):
    # Write-one-to-clear. Each channel's global flag clears its entire group.
    mask |= (mask & 0x11111111) * 15
    write(cpu, DMA, read(cpu, DMA) & ~mask)


class Image:
    def __init__(self, product, *, xip=False):
        group = "examples" if product == "nano_dma" or xip else "tests/sram"
        key = f"{os.environ['TEST_WORKSPACE']}/{group}/{product}/firmware"
        files = runfiles.Create()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            table = elf.get_section_by_name(".symtab")
            self.symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
            segments = [(s["p_paddr"], s.data()) for s in elf.iter_segments("PT_LOAD")]
        app = json.loads(Path(files.Rlocation(key + ".plan.json")).read_bytes())["images"]["app"]
        self.code = app["code"]["origin"]
        self.ram = app["ram"]["origin"]
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(SRAM, 0x80000)
        cpu.mem_map(NOR, 0x1000000)
        for base in (0x50000000, DMA, 0xE000E000):
            cpu.mem_map(base, 4096)
        for address, data in segments:
            cpu.mem_write(address, data)
        cpu.hook_add(UC_HOOK_MEM_WRITE, clear_flags, begin=IFCR, end=IFCR)

    def call(self, func, *args):
        # Call the same adapter used by the image. AAPCS places arguments 5+ on the stack.
        cpu = self.cpu
        sp = self.ram + 0xF000
        cpu.reg_write(arm.UC_ARM_REG_MSP, sp)
        for i, arg in enumerate(args):
            if i < 4:
                cpu.reg_write(arm.UC_ARM_REG_R0 + i, arg)
            else:
                write(cpu, sp + 4 * (i - 4), arg)
        cpu.reg_write(arm.UC_ARM_REG_LR, STOP | 1)
        cpu.emu_start(self.symbols["sf_dma_port_" + func] | 1, STOP, count=2000)
        if cpu.reg_read(arm.UC_ARM_REG_PC) != STOP:
            raise AssertionError(f"{func} failed to return")
        return cpu.reg_read(arm.UC_ARM_REG_R0)


class DmaHardwareTest(unittest.TestCase):
    def boot(self, fault):
        image = Image("nano_dma")
        cpu = image.cpu
        started = []
        vector = IRQ1 + 4 + 16
        pending = False

        def transfer(cpu, _op, addr, _size, control, _):
            nonlocal pending
            if addr not in (ccr(1), ccr(5)) or not control & 1:
                return
            self.assertEqual(read(cpu, 0x50000010) & 1, 1)  # HPSYS_RCC_ESR1.DMAC1
            size, src, dst = struct.unpack("<III", cpu.mem_read(addr + 4, 12))
            started.append((addr, control, size))
            error = addr == ccr(5) and fault == "error"
            if not error:
                cpu.mem_write(dst, bytes(cpu.mem_read(src, size)))
                write(cpu, addr + 4, 0)
            flag = TE if error else TC
            shift = 16 if addr == ccr(5) else 0
            write(cpu, DMA, read(cpu, DMA) | (flag << shift))
            pending = bool(control & flag and read(cpu, ISER)) and fault != "timeout"

        def dispatch(cpu, *_):
            if pending and not cpu.reg_read(arm.UC_ARM_REG_PRIMASK):
                cpu.emu_stop()

        def tick(cpu, *_):
            write(cpu, SYSTICK, 5 | 1 << 16)

        cpu.hook_add(UC_HOOK_MEM_WRITE, transfer, begin=ccr(1), end=ccr(5))
        cpu.hook_add(UC_HOOK_MEM_READ, tick, begin=SYSTICK, end=SYSTICK)
        cpu.hook_add(UC_HOOK_BLOCK, dispatch)
        cpu.reg_write(arm.UC_ARM_REG_MSP, read(cpu, SRAM))
        cpu.emu_start(read(cpu, SRAM + 4), 0, count=100_000)
        if pending:
            # Unicorn has no NVIC. Run the real vector with IPSR set, then resume the thread.
            self.assertEqual(read(cpu, 0xE000E104), 1 << (vector - 16 - 32))
            self.assertEqual(cpu.mem_read(0xE000E400 + vector - 16, 1), b"\xa0")
            pending = False
            saved = cpu.context_save()
            cpu.reg_write(arm.UC_ARM_REG_IPSR, vector)
            cpu.reg_write(arm.UC_ARM_REG_LR, STOP | 1)
            cpu.emu_start(read(cpu, SRAM + 4 * vector), STOP, count=2000)
            self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_PC), STOP)
            cpu.context_restore(saved)
            cpu.emu_start(cpu.reg_read(arm.UC_ARM_REG_PC) | 1, 0, count=100_000)
        self.assertEqual(started, [(ccr(1), 0x40CB, 513), (ccr(5), 0x40CB, 513)])
        self.assertEqual(
            read(cpu, image.symbols["sf_exit_status"]), {None: 0, "error": 5, "timeout": 4}[fault]
        )
        self.assertEqual(read(cpu, DMA), 0)
        for channel in (1, 5):
            self.assertEqual(read(cpu, ccr(channel)) & 0xF, 0)

    def test_nano_irq_and_polling(self):
        for fault in (None, "error", "timeout"):
            with self.subTest(fault=fault):
                self.boot(fault)

    def test_request_mux_and_circular_channels(self):
        for product in ("nano_dma", "sf32lb57_lcd_dma"):
            image = Image(product)
            cpu = image.cpu
            classic = product == "nano_dma"
            spi = 0x50095010 if classic else 0x50095014
            # Public request order, RX then TX. UART RDR and TDR are separate words.
            endpoints = (
                (29, spi),
                (28, spi),
                (5, 0x50084024),
                (4, 0x50084028),
                (31, spi + 0x1000),
                (30, spi + 0x1000),
                (7, 0x50085024),
                (6, 0x50085028),
                (27, 0x50086024),
                (26, 0x50086028),
            )
            for request, (source, data) in enumerate(endpoints, 1):
                channel = 1 + (request - 1) % 8
                with self.subTest(product=product, request=request, channel=channel):
                    mux = CSELR1 + 4 * ((channel - 1) // 4)
                    shift = 8 * ((channel - 1) % 4)
                    mask = 0x3F if classic else 0x7F
                    write(cpu, mux, 0xFFFFFFFF)
                    image.call("select", channel, request)
                    self.assertEqual(read(cpu, mux), 0xFFFFFFFF ^ ((mask ^ source) << shift))
                    addr = ccr(channel)
                    # The fifth word is writable burst size on 52, read-only status on 57.
                    write(cpu, addr + 16, 7)
                    rx = request % 2
                    dst, src = (image.ram, 0) if rx else (0, image.code)
                    self.assertEqual(image.call("start", channel, request, dst, src, 64, RING), 0)
                    control = 0xAF | (0x2000 if rx else 0x10)
                    self.assertEqual(
                        struct.unpack("<5I", cpu.mem_read(addr, 20)),
                        (control, 64, data, dst or src, 0 if classic else 7),
                    )
                    for flag in (HT, TC, HT, TE):
                        write(cpu, DMA, flag << (4 * (channel - 1)))
                        self.assertEqual(image.call("ack", channel), flag)
                        self.assertEqual(read(cpu, DMA), 0)
                    image.call("stop", channel)
                    self.assertEqual(read(cpu, addr) & 0x2F, 0)

    def test_gpdma_linked_channels_are_busy(self):
        image = Image("sf32lb57_lcd_dma")
        # LCR1 and LCR2 follow each channel's repeat/stride pair. LCR3..8 are contiguous.
        for channel, offset in ((1, 0xE4), (2, 0xF0), (3, 0xF4), (8, 0x108)):
            with self.subTest(channel=channel):
                write(image.cpu, DMA + offset, 2)  # BUSY with CCR.EN clear
                self.assertEqual(image.call("available", channel), 0)
                write(image.cpu, DMA + offset, 0)
                self.assertEqual(image.call("available", channel), 1)
                if channel <= 2:
                    repeat = DMA + offset - 8
                    image.cpu.mem_write(repeat, b"\xff" * 8)
                    image.call("select", channel, 0)
                    self.assertEqual(image.cpu.mem_read(repeat, 8), bytes(8))

    def test_missed_circular_boundary(self):
        for product in ("nano_dma", "sf32lb57_lcd_dma"):
            with self.subTest(product=product):
                image = Image(product)
                self.assertEqual(image.call("start", 1, 1, image.ram, 0, 64, RING), 0)

                # Simulate TC arriving between the ISR snapshot and the HT clear.
                def next_half(cpu, *_):
                    write(cpu, DMA, TC)

                write(image.cpu, DMA, HT)
                image.cpu.hook_add(UC_HOOK_MEM_WRITE, next_half, begin=IFCR, end=IFCR)
                self.assertEqual(image.call("ack", 1), TE)
                self.assertEqual(read(image.cpu, DMA), TC)

    def test_dma_permissions(self):
        for product in ("nano_dma", "sf32lb57_lcd_dma"):
            with self.subTest(product=product):
                image = Image(product)
                for addr in (image.code, image.ram - 4):
                    self.assertEqual(image.call("start", 1, 1, addr, 0, 8, WAIT), 1)
                self.assertEqual(image.call("start", 1, 2, 0, image.code, 8, ONCE), 0)
                self.assertEqual(image.call("start", 1, 2, 0, image.code, 8, ONCE), 3)
                write(image.cpu, DMA, TC | HT)
                self.assertEqual(image.call("ack", 1), TC)
                self.assertEqual(read(image.cpu, DMA), HT)
                image.call("stop", 1)
                self.assertEqual(read(image.cpu, DMA), 0)
                # A sleeping owner enables the channel's vector only while it waits.
                write(image.cpu, ISER, 0)
                self.assertEqual(image.call("start", 1, 2, 0, image.code, 8, WAIT), 0)
                self.assertEqual((read(image.cpu, ccr(1)) & 0xF, read(image.cpu, ISER)), (0xB, 0))
                image.call("listen", 1, 1)
                self.assertEqual(read(image.cpu, ISER), 1 << (IRQ1 - 32))

    def test_xip_constants_use_the_flash_bus_alias(self):
        image = Image("sf32lb57_lcd_dma", xip=True)
        self.assertEqual(image.code >> 24, NOR >> 24)
        self.assertEqual(image.call("start", 1, 1, image.code, 0, 8, WAIT), 1)
        self.assertEqual(image.call("start", 1, 2, 0, image.code, 8, WAIT), 0)
        self.assertEqual(read(image.cpu, ccr(1) + 12), image.code + 0x50000000)


if __name__ == "__main__":
    unittest.main()
