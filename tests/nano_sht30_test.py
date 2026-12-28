"""Run Nano's SHT30 image from reset through the real runtime, driver and sensor code."""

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
    UC_HOOK_INTR,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)

SRAM = 0x20000000
PA41, PA42, PINR = 0x500030D8, 0x500030DC, 0x5000B048
WAKE_PE, WAKE_PS = 0x500CB06C, 0x500CB070
I2C1 = 0x5009C000
TCR, SR, DBR = I2C1 + 4, I2C1 + 12, I2C1 + 16
LCR, WCR, BMR = I2C1 + 0x18, I2C1 + 0x1C, I2C1 + 0x24
SYSTICK, ICSR, VTOR = 0xE000E010, 0xE000ED04, 0xE000ED08
PENDSVSET = 1 << 28
SF_ERR_IO, SF_ERR_NACK = 5, 6
WFI = b"\x30\xbf"
UNFINISHED = 0xFFFFFFFF  # Startup initializes sf_exit_status to -1.


def read(cpu, addr):
    return int.from_bytes(cpu.mem_read(addr, 4), "little")


def write(cpu, addr, value):
    cpu.mem_write(addr, struct.pack("<I", value))


class SystemTimer:
    """Unicorn has no NVIC. Supply basic exception frames for these integer-only tasks.

    Run the image's own SVC, PendSV and SysTick handlers. Advance time only in WFI,
    where Unicorn stops, or while polling COUNTFLAG. There is no instruction-level
    timing or nesting.
    """

    frame = (
        arm.UC_ARM_REG_R0,
        arm.UC_ARM_REG_R1,
        arm.UC_ARM_REG_R2,
        arm.UC_ARM_REG_R3,
        arm.UC_ARM_REG_R12,
        arm.UC_ARM_REG_LR,
        arm.UC_ARM_REG_PC,
        arm.UC_ARM_REG_XPSR,
    )

    def __init__(self, cpu, runtime):
        self.ticks = 0
        self.expired = False
        if runtime == "baremetal":
            cpu.hook_add(UC_HOOK_MEM_READ, self.poll, begin=SYSTICK, end=SYSTICK)
        else:
            cpu.hook_add(UC_HOOK_INTR, self.exception)
            cpu.hook_add(UC_HOOK_BLOCK, self.dispatch)

    def poll(self, cpu, *_):
        if read(cpu, SYSTICK) & 7 == 5:
            self.ticks += 1
            write(cpu, SYSTICK, 5 | (1 << 16))

    def sleep(self, cpu):
        """Expire SysTick, which ends WFI once per kernel tick."""
        self.ticks += 1
        write(cpu, SYSTICK, 7 | (1 << 16))
        write(cpu, SYSTICK + 8, 0)
        self.expired = True

    def enter(self, cpu, vector):
        # Cortex-M stacks the interrupted thread on its current SP and enters on MSP.
        sp = cpu.reg_read(arm.UC_ARM_REG_SP)
        frame = list(cpu.reg_read_batch(self.frame))
        if sp & 4:
            frame[7] |= 1 << 9  # Stack alignment padding in the saved xPSR.
        sp = (sp & ~7) - 32
        cpu.mem_write(sp, struct.pack("<8I", *frame))
        cpu.reg_write(arm.UC_ARM_REG_SP, sp)
        use_psp = cpu.reg_read(arm.UC_ARM_REG_CONTROL) & 2
        cpu.reg_write(arm.UC_ARM_REG_IPSR, vector)
        cpu.reg_write(arm.UC_ARM_REG_LR, 0xFFFFFFFD if use_psp else 0xFFFFFFF9)
        cpu.reg_write(arm.UC_ARM_REG_PC, read(cpu, read(cpu, VTOR) + 4 * vector))

    def exception(self, cpu, number, _):
        if number == 2:  # Unicorn SVC
            self.enter(cpu, 11)
            return
        # The kernel may have selected another thread's frame on exception return.
        exc_return = cpu.reg_read(arm.UC_ARM_REG_PC) | 1
        if number != 8 or exc_return not in (0xFFFFFFF9, 0xFFFFFFFD):
            raise AssertionError(f"unexpected CPU exception {number} at {exc_return:#x}")
        stack = arm.UC_ARM_REG_PSP if exc_return & 4 else arm.UC_ARM_REG_MSP
        sp = cpu.reg_read(stack)
        frame = struct.unpack("<8I", cpu.mem_read(sp, 32))
        cpu.reg_write(stack, sp + 32 + (4 if frame[7] & (1 << 9) else 0))
        control = (cpu.reg_read(arm.UC_ARM_REG_CONTROL) & ~2) | ((exc_return & 4) >> 1)
        cpu.reg_write(arm.UC_ARM_REG_CONTROL, control)
        cpu.reg_write(arm.UC_ARM_REG_IPSR, 0)
        for reg, value in zip(self.frame, frame):
            cpu.reg_write(reg, value | 1 if reg == arm.UC_ARM_REG_PC else value)

    def dispatch(self, cpu, _pc, _size, _):
        pending = read(cpu, ICSR) & PENDSVSET
        if not pending and not self.expired:
            return
        masks = (arm.UC_ARM_REG_IPSR, arm.UC_ARM_REG_PRIMASK, arm.UC_ARM_REG_BASEPRI)
        if any(cpu.reg_read(r) for r in masks):
            return
        if pending:
            write(cpu, ICSR, 0)
            self.enter(cpu, 14)
        else:
            self.expired = False
            self.enter(cpu, 15)


class NanoSht30Test(unittest.TestCase):
    def boot(self, runtime, fault, *, asynchronous=False):
        folder = "examples/nano_sht30" if runtime == "baremetal" else f"tests/nano_sht30/{runtime}"
        if asynchronous:
            folder = "examples/nano_i2c_async"
        key = f"{os.environ['TEST_WORKSPACE']}/{folder}/firmware"
        files = runfiles.Create()
        image = Path(files.Rlocation(key + ".bin")).read_bytes()
        with Path(files.Rlocation(key + "_app.elf")).open("rb") as stream:
            table = ELFFile(stream).get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
        cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(SRAM, 0x80000)
        for base in (0x50000000, 0x50003000, 0x5000B000, 0x500CB000, I2C1, 0xE000E000):
            cpu.mem_map(base, 4096)
        cpu.mem_write(SRAM, image)
        cpu.mem_write(SRAM + 0x40000, b"\xa5" * 0x40000)
        write(cpu, BMR, 3)  # Idle SCL and SDA.
        timer = SystemTimer(cpu, runtime)
        # Two SHT30 words including CRC bytes, representing 25 C and 60 percent RH.
        reply = bytearray.fromhex("66 66 93 99 99 be")
        if fault == "crc":
            reply[-1] ^= 1
        traffic = []
        reading = False
        pending = 0
        enabled = False
        # An RTOS task sleeps on the controller interrupt in both drivers.
        interrupts = asynchronous or runtime != "baremetal"
        irq = 61  # I2C1
        ier = I2C1 + 8
        iser, icer = 0xE000E104, 0xE000E184
        mask = 1 << (irq - 32)

        def irq_mask(cpu, _op, address, _size, value, _):
            nonlocal enabled
            if value & mask:
                enabled = address == iser
                write(cpu, iser, value if enabled else 0)

        def acknowledge(cpu, _op, _address, _size, value, _):
            nonlocal pending
            pending &= ~value

        def dispatch(cpu, _pc, _size, _):
            if not enabled or not (pending & read(cpu, ier)):
                return
            masks = (arm.UC_ARM_REG_IPSR, arm.UC_ARM_REG_PRIMASK, arm.UC_ARM_REG_BASEPRI)
            if any(cpu.reg_read(r) for r in masks):
                return
            timer.enter(cpu, 16 + irq)

        if interrupts:
            for address in (iser, icer):
                cpu.hook_add(UC_HOOK_MEM_WRITE, irq_mask, begin=address, end=address)
            cpu.hook_add(UC_HOOK_MEM_WRITE, acknowledge, begin=SR, end=SR)
            cpu.hook_add(
                UC_HOOK_MEM_READ, lambda cpu, *_: write(cpu, SR, pending), begin=SR, end=SR
            )
            cpu.hook_add(UC_HOOK_BLOCK, dispatch)
            if runtime == "baremetal":  # The RTOS timer already handles exception returns.
                cpu.hook_add(UC_HOOK_INTR, timer.exception)

        def byte_transfer(cpu, _op, _addr, _size, command, _):
            nonlocal reading, pending
            self.assertTrue(read(cpu, I2C1) & 4)
            data = read(cpu, DBR) & 0xFF
            status = 0x40  # TX empty
            if command == 16:  # Master abort
                data, status = None, 0
            elif command == 3:  # START plus address
                reading = bool(data & 1)
                if fault == "nack":
                    status |= 2
            elif reading:
                data, status = None, 0x80  # RX full
                write(cpu, DBR, reply.pop(0))
            traffic.append((command, data, timer.ticks))
            if interrupts:
                if command & 4:  # STOP detected with the last byte
                    status |= 0x1000
                pending = 0 if fault == "stall" else status
            else:
                write(cpu, SR, status)

        cpu.hook_add(UC_HOOK_MEM_WRITE, byte_transfer, begin=TCR, end=TCR)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(arm.UC_ARM_REG_MSP, sp)
        for _ in range(1000):  # Each stop is one idle tick or the final halt.
            cpu.emu_start(pc | 1, 0, timeout=2_000_000, count=100_000)
            pc = cpu.reg_read(arm.UC_ARM_REG_PC)
            self.assertEqual(cpu.mem_read(pc - 2, 2), WFI)
            if read(cpu, symbols["sf_exit_status"]) != UNFINISHED:
                break
            if not (enabled and pending & read(cpu, ier)):  # A pending IRQ ends WFI at once.
                timer.sleep(cpu)
        self.assertEqual(cpu.mem_read(SRAM + 0x7FC00, 0x400), b"\xa5" * 0x400)
        self.assertEqual((read(cpu, PA41), read(cpu, PA42)), (0x74, 0x74))
        self.assertEqual((read(cpu, WAKE_PE), read(cpu, WAKE_PS)), (0x6000, 0x6000))
        self.assertEqual(read(cpu, PINR), 41 | (42 << 8))
        self.assertEqual((read(cpu, LCR), read(cpu, WCR)), ((237 << 9) | 511, 115))
        self.assertFalse(read(cpu, I2C1) & 4)  # Closed even on error.
        status = read(cpu, symbols["sf_exit_status"])
        self.assertEqual(
            status, {None: 0, "crc": SF_ERR_IO, "nack": SF_ERR_NACK, "stall": 4}[fault]
        )
        if interrupts:
            self.assertFalse(enabled)
            self.assertEqual(read(cpu, ier), 0)
        sample = struct.unpack("<iI", cpu.mem_read(symbols["sample"], 8))
        self.assertEqual(sample, (0, 0) if fault else (25000, 60000))
        if fault == "stall":
            self.assertEqual(traffic, [(3, 0x88, 0), (16, None, 50)])
        elif fault == "nack":
            self.assertEqual(traffic, [(3, 0x88, 0), (16, None, 0)])
        else:
            self.assertEqual(read(cpu, SYSTICK + 4), 47999)
            # Write 0x2400 with STOP, wait 20 ticks, then read with NACK+STOP on byte six.
            self.assertEqual(
                traffic,
                [(3, 0x88, 0), (1, 0x24, 0), (5, 0, 0), (3, 0x89, 20)]
                + [(1, None, 20)] * 5
                + [(13, None, 20)],
            )

    def test_interrupt_measurement(self):
        for fault in (None, "crc", "nack", "stall"):
            with self.subTest(fault=fault):
                self.boot("baremetal", fault, asynchronous=True)

    def test_measurement(self):
        for runtime in ("baremetal", "freertos", "rtx5"):
            # A stalled bus costs a sleeping task the same 50 ticks as the async example.
            stall = () if runtime == "baremetal" else ("stall",)
            for fault in (None, "crc", "nack", *stall):
                with self.subTest(runtime=runtime, fault=fault):
                    self.boot(runtime, fault)


if __name__ == "__main__":
    unittest.main()
