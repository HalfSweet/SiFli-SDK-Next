"""Play and record through the codec endpoint of both chips with modeled registers and DMA."""

import math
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

RAM, RCC, DMA, CODEC, PMUC = 0x20000000, 0x50000000, 0x50081000, 0x50088000, 0x500CA000
SYSTICK, STOP = 0xE000E010, RAM + 0x7FFF0
RSTR2, ENR1, ENR2, ESR2, ECR2 = RCC + 4, RCC + 8, RCC + 12, RCC + 20, RCC + 28
GATE_CODEC, GATE_PRC = 1 << 19, 1 << 20
IRQ1, TC, HT = 50, 2, 4
# Enabled word ring with all three interrupts, to and from the peripheral.
RING_TX, RING_RX = 0xABF, 0x2AAF
PERIOD = 16  # Samples: half of the ring of the firmware.

# Audio processor. The playback path of SF32LB57 lies 16 bytes higher.
P_CFG, P_STB, P_TX0, P_TX0_ENTRY, P_RX0, P_RX0_ENTRY = 4, 8, 0x10, 0x14, 0x30, 0x34
# Codec.
C_CFG, C_DAC_CFG, C_ADC_CFG, C_ADC_CH0, C_DAC_CH0, C_DAC_EXT = 4, 0x10, 0x14, 0x20, 0x30, 0x34
C_DEBUG, C_BG0, C_REFGEN, C_PLL0, C_PLL2, C_PLL3 = 0x58, 0x74, 0x80, 0x84, 0x8C, 0x90
C_PLL4, C_PLL6 = 0x94, 0x9C
C_STAT, C_CAL, C_RESULT = 0xA0, 0xA4, 0xA8
DAC_STAGES = {22: "vcm", 21: "amp", 0: "offset", 23: "dac"}
NOT_LOCKED = 1000


def section(b0, b1, b2, a1, a2):
    """The register words of one equalizer section: 21 fractional bits, feedback negated."""
    values = (b0, b1, -a1, b2, -a2)
    return [math.floor(value * 2**21 + 0.5) & 0xFFFFFF for value in values]


# The table of the firmware.
EQUALIZER = (
    section(0.893867433, -1.454610722, 0.680591867, -1.454610722, 0.574459300)
    + section(1.019374046, -1.959555547, 0.941693413, -1.959555547, 0.961067459)
    + [2092371, 12612199, 4164961, 2072738, 14709203]
)
# What the design and export routines of SiFli_EQ 1.1.6 give for the first two sections as
# "Band EQ" at 16 kHz: 1 kHz, -6 dB, Q 1 and 100 Hz, 6 dB, Q 0.7. Taken from the tool by
# running those routines in an emulator.
SIFLI_EQ = [0x1C9A90, 0xD173D4, 0x2E8C2C, 0x15C769, 0xED9E08]
SIFLI_EQ += [0x209EB6, 0xC14B52, 0x3EB4AE, 0x1E225A, 0xE13EEF]
EQ_STEPS = ["clear", "release", "stage", "sides"]


class CodecTest(unittest.TestCase):
    def word(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def put(self, address, value):
        self.cpu.mem_write(address, struct.pack("<I", value))

    def clocked(self, gate):
        self.assertTrue(self.word(ENR2) & gate)

    # ---- Reset and clock controller ----
    def write_rcc(self, _cpu, _access, address, _size, value, _ctx):
        if address in (ESR2 - 4, ESR2):
            self.put(address - 8, self.word(address - 8) | value)
        elif address in (ECR2 - 4, ECR2):
            self.put(address - 16, self.word(address - 16) & ~value)
        elif address == RSTR2 and value:
            self.assertIn(value, (GATE_CODEC, GATE_PRC))
            self.clocked(value)
            if value == GATE_CODEC:
                self.powered_down()
            (self.codec if value == GATE_CODEC else self.prc).clear()
            if value == GATE_PRC:
                self.cleared, self.eq_steps = 0, []
            self.resets.append(value)

    # ---- Codec ----
    def powered_down(self):
        """Close turns every analog part off itself, whatever the reset covers."""
        regs, clk_dig = self.codec, 1 << 25 if self.sf57 else 1 << 23
        self.assertEqual(regs.get(C_PLL0, 0) & (1 << 15 | 1 << 27 | 1 << 28), 0)
        self.assertEqual(regs.get(C_PLL2, 0) & (1 << 13), 0)
        self.assertEqual(regs.get(C_PLL3, 0) & (1 << 30), 0)
        self.assertEqual(regs.get(C_PLL4, 0) & clk_dig, 0)
        self.assertEqual((regs.get(C_REFGEN, 0) & 1, regs.get(C_BG0, 0) & 1), (0, 0))
        self.assertEqual(regs.get(self.dac1, 0) & (1 << 0 | 7 << 21), 0)
        self.assertEqual(regs.get(self.adc1 + 4, 0) & (1 << 3), 0)
        self.assertEqual(regs.get(self.ana, 0) & 3, 0)  # Bias, and the switch of SF32LB57.

    def read_codec(self, _cpu, offset, _size, _ctx):
        self.clocked(GATE_CODEC)
        regs = self.codec
        if offset == C_CAL:
            return regs.get(offset, 0) | ((regs.get(offset, 0) & 1) << 1)
        if offset == C_RESULT:
            # Free-running VCO with the loop open: ten counts per tuning step.
            pll0 = regs[C_PLL0]
            self.assertEqual(pll0 & (1 << 5 | 1 << 15 | 1 << 27 | 1 << 28), 0x18008020)
            self.assertTrue(regs[C_PLL2] & (1 << 18))
            self.assertEqual(regs[C_CAL], 2000 << 16 | 1)
            code = (pll0 >> 17) & 31
            self.tuned.append(code)
            return (1700 + 10 * code) << 16 | 2000
        if offset == C_STAT:
            self.assertEqual(regs[C_PLL0] & (31 << 17 | 1 << 5), 13 << 17)
            # 44.1 MHz: SDIN, FCW 4, updated, sigma-delta on and fed.
            self.assertEqual(regs[C_PLL3], 0x5999A | 4 << 20 | 1 << 25 | 1 << 30)
            self.assertEqual(regs[C_PLL2] & (1 << 8 | 1 << 13 | 1 << 18), 1 << 8 | 1 << 13)
            self.locks += 1
            return int(self.unlocked or self.locks == 1)
        return regs.get(offset, 0)

    def write_codec(self, _cpu, offset, _size, value, _ctx):
        self.clocked(GATE_CODEC)
        regs = self.codec
        before = regs.get(offset, 0)
        if offset == C_CAL:
            value &= ~2  # Done is a status.
        regs[offset] = value
        started = value & ~before
        if offset == C_CFG and started & 1:
            self.assertTrue(self.word(self.hxt) & (1 << 8))
            self.assertEqual(regs[C_BG0] & 0x1FFF, 0x1931 & ~0x80)
            self.assertEqual(regs[C_REFGEN] & 0x23, 1)
            # The output is up and muted, and it chose the start delay of the converter.
            self.assertEqual(value & 0x1A, 0x1A)
            self.assertEqual(self.stages[-1], "dac")
            self.assertEqual(regs[C_ADC_CH0], 0x00010A1D)
            self.assertEqual(regs[self.adc1 + 4], 0xC)  # Enabled, out of reset and clear.
            self.assertEqual(regs[self.ana] & 2, 2)
            self.adc.append((regs[C_ADC_CFG], regs[C_PLL6], regs[self.adc1]))
        if offset == C_CFG and started & 2:
            self.assertTrue(self.word(self.hxt) & (1 << 8))
            self.assertEqual(value & 0x18, 0x18)
            self.assertEqual(regs[C_DAC_CH0], 0x029BF60B)  # Muted at 0 dB.
            self.assertEqual((regs[C_DAC_EXT], regs[C_DEBUG]), (0x17, 0x100FF))
        if offset == self.dac1 and started & 1 << 22:
            # The analog part starts with its clocks selected and the dividers released.
            self.assertTrue(regs[C_CFG] & 2 and regs[C_PLL2] & 1 << 8)
            self.dac.append((regs[C_DAC_CFG], regs[C_PLL4]))
        if offset == self.dac1:
            self.stages += [name for bit, name in DAC_STAGES.items() if started & 1 << bit]
            stopped = before & ~value
            self.stages += ["-" + name for bit, name in DAC_STAGES.items() if stopped & 1 << bit]
        if offset == C_DAC_CH0 and regs.get(C_CFG, 0) & 2:
            self.assertEqual(value & 0xFFFF00FD, 0x029B0009)
            # Muted, or with the silent fine code around a change of the mute bit.
            silent = value & 2 or value >> 12 & 15 == 15
            volume = None if silent else (value >> 8 & 15, value >> 12 & 15)
            if volume != (self.volumes[-1] if self.volumes else None):
                # The output stays silent until samples arrive.
                self.assertTrue(volume is None or self.prc.get(P_TX0, 0) & 1)
                self.volumes.append(volume)
        if offset == C_DEBUG:
            # The idle code replaces the samples exactly while the output is muted.
            self.assertEqual(value, 0x100FF if regs.get(C_DAC_CH0, 0) & 2 else 0xFF)
        if offset == C_ADC_CH0 and regs.get(C_CFG, 0) & 1:
            self.mic.append((value >> 8 & 15, value >> 12 & 15))

    # ---- Audio processor ----
    def read_prc(self, _cpu, offset, _size, _ctx):
        self.clocked(GATE_PRC)
        value = self.prc.get(offset, 0)
        if not self.sf57 and offset == self.path + 4:
            value |= (value >> 30) << 28  # Each converter reports its cleared filter.
        if offset == self.path + 4 and value & self.eq_clear and self.word(self.inject) != 2:
            value |= self.eq_clear >> 1  # So does the equalizer, unless the test holds it back.
        return value

    def equalize(self, before, value):
        """The steps of the vendor driver, each with the clock of the idle path not gated."""
        fields = self.eq_clear | self.eq_stage | 3 << 12
        changed = (value ^ before) & fields
        if not changed:
            return
        if not (value & fields or before & self.eq_clear):
            self.eq_steps = []  # Bypassed by the routing.
            return
        self.assertEqual(self.prc.get(P_CFG, 0) & (1 << 8), 0)
        if changed & self.eq_clear:
            rising = bool(value & self.eq_clear)
            self.assertEqual(self.eq_steps, EQ_STEPS[: 1 - rising])
            self.assertEqual(value & fields, self.eq_clear * rising)
            self.eq_steps = EQ_STEPS[: 2 - rising]
            self.eq_words = []
        elif changed & self.eq_stage:
            self.assertEqual(self.eq_steps, EQ_STEPS[:2])
            self.eq_steps = EQ_STEPS[:3]
        else:
            self.assertEqual((self.eq_steps, value & 3 << 12), (EQ_STEPS[:3], 3 << 12))
            self.eq_steps = EQ_STEPS[:]

    def armed(self, entry):
        rings = [ring for ring in self.rings.values() if ring["device"] == self.prc_base + entry]
        self.assertEqual(len(rings), 1)
        return rings[0]

    def write_prc(self, _cpu, offset, _size, value, _ctx):
        self.clocked(GATE_PRC)
        regs = self.prc
        before = regs.get(offset, 0)
        if offset == self.path + 4:
            value &= ~(self.eq_clear >> 1 | (0 if self.sf57 else 3 << 28))  # Done is a status.
        regs[offset] = value
        if offset == self.path:
            self.cleared = 0  # Each routing empties the converter once.
        if offset == self.path + 4 and (value ^ before) & (3 << 30 if not self.sf57 else 1 << 27):
            self.cleared += 1
        if offset == self.path + 4 and before & ~value & self.eq_clear:
            if self.word(self.inject) == 2:
                # Given up: nothing else of the equalizer is written.
                self.put(self.inject, 0)
                self.eq_steps = []
                self.timeouts += 1
                return
        if offset == self.path + 4:
            self.equalize(before, value)
        if offset >= self.path + 0x20:
            # A coefficient, in order behind the other steps and before the clock is gated again.
            self.assertEqual((self.eq_steps, regs[P_CFG] & (1 << 8)), (EQ_STEPS, 0))
            self.assertEqual(offset, self.path + 0x20 + 4 * len(self.eq_words))
            self.eq_words.append(value)
        if offset == P_CFG and value & ~before & 2:
            # The paths are emptied once nothing runs any more.
            self.assertEqual(value & (1 | 3 << 6), 0)
            self.assertEqual((regs.get(P_TX0, 0), regs.get(P_RX0, 0)), (0, 0))
            self.emptied += 1
        if offset not in (P_TX0, P_RX0) or not value:
            return
        if value == 8:
            # The request is masked while DMA is not armed.
            entry = self.prc_base + offset + 4
            self.assertFalse(any(ring["device"] == entry for ring in self.rings.values()))
            return
        self.assertEqual(value, 1)  # 16-bit mono
        ring = self.armed(offset + 4)
        self.assertEqual(ring["control"], RING_TX if offset == P_TX0 else RING_RX)
        self.assertEqual(ring["words"], PERIOD)
        request = self.word(DMA + 0xA8) >> (8 * (ring["channel"] - 1)) & 63
        self.assertEqual(request, 51 if offset == P_TX0 else 53)
        # The last stream is the one at 44.1 kHz from the PLL.
        pll = len(self.streams) == 3
        self.assertEqual(regs[P_STB], (1000 if pll else 3000) * 0x10001)
        self.assertEqual(regs[P_CFG] & 0xF0300, 3 << 16 | 1 << 8 | pll << 9)
        if offset == P_TX0:
            self.assertTrue(regs[P_CFG] & (1 << 6))
            # Channel 0 alone on both sides at 0 dB, straight to the codec.
            self.assertEqual(regs[self.path], 0x0A280606)
            self.assertEqual(regs[self.path + 8], 0)
            if self.streams:
                self.assertEqual((regs[self.path + 4], self.eq_steps), (0xA28, []))
            else:
                # The first stream alone is equalized: three sections on both sides.
                self.assertEqual(regs[self.path + 4], 0xA28 | 3 << 14 | 3 << 12)
                self.assertEqual((self.eq_steps, self.eq_words), (EQ_STEPS, EQUALIZER))
            self.assertEqual(self.cleared, 2)
            self.assertTrue(self.codec[C_DAC_CH0] & 2)
            silence = bytes(4 * PERIOD)
            self.assertEqual(bytes(self.cpu.mem_read(ring["memory"], 4 * PERIOD)), silence)
        else:
            self.assertTrue(regs[P_CFG] & (1 << 7))
            self.assertEqual(regs[self.path + 0x10], 0x606)
        self.streams.append("playback" if offset == P_TX0 else "capture")

    # ---- DMA ----
    def write_dma(self, _cpu, _access, address, _size, value, _ctx):
        if address == DMA + 4:
            mask = value | ((value & 0x11111111) * 15)
            self.put(DMA, self.word(DMA) & ~mask)
            return
        channel, field = divmod(address - DMA - 8, 20)
        channel += 1
        if field or channel > 8:
            return
        if not value & 1:
            self.rings.pop(channel, None)
            return
        self.assertTrue(self.word(ENR1) & 1)
        words, device, memory = struct.unpack("<3I", self.cpu.mem_read(address + 4, 12))
        self.rings[channel] = {
            "channel": channel,
            "control": value,
            "words": words,
            "device": device,
            "memory": memory,
            "half": 0,
        }
        self.arms.append(device - self.prc_base)

    def running(self, ring):
        capture = ring["device"] == self.prc_base + P_RX0_ENTRY
        enabled = self.prc.get(P_RX0 if capture else P_TX0, 0) & 1
        return bool(enabled and self.prc.get(P_CFG, 0) & 1 and self.word(ENR2) & GATE_PRC)

    def tick(self, _cpu, _access, _address, _size, _value, _ctx):
        """One period passes with each millisecond that the firmware waits."""
        self.put(SYSTICK, 5 | 1 << 16)
        late = self.inject and self.word(self.inject) == 1
        for ring in self.rings.values():
            if not self.running(ring) or any(irq == ring["channel"] for irq, _ in self.pending):
                continue
            capture = ring["device"] == self.prc_base + P_RX0_ENTRY
            flags = 0
            for _ in range(2 if late and not capture else 1):
                half = ring["memory"] + 2 * PERIOD * ring["half"]
                if capture:
                    samples = range(self.heard, self.heard + PERIOD)
                    self.cpu.mem_write(half, struct.pack(f"<{PERIOD}h", *samples))
                    self.heard += PERIOD
                else:
                    self.played += struct.unpack(f"<{PERIOD}h", self.cpu.mem_read(half, 2 * PERIOD))
                flags |= TC if ring["half"] else HT
                ring["half"] ^= 1
            if late and not capture:
                self.put(self.inject, 0)
                self.late_at = len(self.played)
            self.pending.append((ring["channel"], flags))

    def irq_enable(self, _cpu, _access, address, _size, value, _ctx):
        mask = value << (8 * (address & 0x7F))
        self.enabled = self.enabled & ~mask if address & 0x80 else self.enabled | mask

    def pause_for_irq(self, cpu, *_args):
        if (
            self.pending
            and not cpu.reg_read(arm.UC_ARM_REG_PRIMASK)
            and not cpu.reg_read(arm.UC_ARM_REG_IPSR)
        ):
            cpu.emu_stop()

    def deliver(self, channel, flags):
        """Unicorn has no NVIC. Enter the linked vector and resume the interrupted thread."""
        cpu, irq = self.cpu, IRQ1 + channel - 1
        if channel not in self.rings:
            return  # Stopped before the interrupt was taken.
        self.assertTrue(self.enabled & (1 << irq))
        self.assertEqual(cpu.mem_read(0xE000E400 + irq, 1), b"\xa0")
        self.put(DMA, self.word(DMA) | flags << (4 * (channel - 1)))
        saved = cpu.context_save()
        cpu.reg_write(arm.UC_ARM_REG_IPSR, irq + 16)
        cpu.reg_write(arm.UC_ARM_REG_LR, STOP | 1)
        cpu.emu_start(self.word(self.vectors + 4 * (16 + irq)), STOP, count=100_000)
        self.assertEqual(cpu.reg_read(arm.UC_ARM_REG_PC), STOP)
        self.assertEqual(self.word(DMA), 0)
        cpu.context_restore(saved)

    def boot(self, sf57, unlocked=False):
        self.sf57, self.unlocked = sf57, unlocked
        self.prc_base = 0x50087000 if sf57 else 0x50005000
        self.path = 0x60 if sf57 else 0x50
        # The equalizer has 16 sections on SF32LB57 and 10 on SF32LB52.
        self.eq_clear, self.eq_stage = (1 << 20, 31 << 14) if sf57 else (1 << 19, 15 << 14)
        self.eq_steps, self.eq_words, self.timeouts = [], [], 0
        self.hxt = PMUC + (0x6C if sf57 else 0x68)
        self.ana, self.adc1, self.dac1 = (0xB0, 0xB4, 0xD4) if sf57 else (0xAC, 0xB0, 0xC0)
        product = f"tests/audio/codec/sf32lb{57 if sf57 else 52}"
        prefix = f"{os.environ['TEST_WORKSPACE']}/{product}/firmware"
        files = runfiles.Create()
        image = Path(files.Rlocation(prefix + ".bin")).read_bytes()
        with Path(files.Rlocation(prefix + "_app.elf")).open("rb") as stream:
            elf = ELFFile(stream)
            self.vectors = elf.get_section_by_name(".text")["sh_addr"]
            table = elf.get_section_by_name(".symtab")
            symbols = {s.name: s["st_value"] for s in table.iter_symbols()}
        self.inject = 0

        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(arm.UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(RAM, 0x80000)
        cpu.mem_write(self.vectors, image)
        for base in (RCC, DMA, PMUC, 0xE000E000):
            cpu.mem_map(base, 4096)
        self.codec, self.prc, self.rings, self.pending = {}, {}, {}, []
        self.resets, self.tuned, self.adc, self.dac, self.stages = [], [], [], [], []
        self.volumes, self.mic, self.streams, self.arms, self.played = [], [], [], [], []
        self.locks = self.cleared = self.emptied = self.enabled = self.late_at = 0
        self.heard = 100
        cpu.mmio_map(CODEC, 4096, self.read_codec, None, self.write_codec, None)
        cpu.mmio_map(self.prc_base, 4096, self.read_prc, None, self.write_prc, None)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.write_rcc, begin=RCC, end=ECR2)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.write_dma, begin=DMA + 4, end=DMA + 0xA7)
        cpu.hook_add(UC_HOOK_MEM_WRITE, self.irq_enable, begin=0xE000E100, end=0xE000E18C)
        cpu.hook_add(UC_HOOK_MEM_READ, self.tick, begin=SYSTICK, end=SYSTICK)
        cpu.hook_add(UC_HOOK_BLOCK, self.pause_for_irq)
        self.put(self.hxt, 0x55 << 16)  # Unrelated crystal settings

        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(arm.UC_ARM_REG_SP, sp)
        self.inject = symbols["codec_injection"]
        for _ in range(400):
            cpu.emu_start(pc, 0, timeout=20_000_000, count=3_000_000)
            if not self.pending:
                break
            self.deliver(*self.pending.pop(0))
            pc = cpu.reg_read(arm.UC_ARM_REG_PC) | 1
        else:
            self.fail("The firmware did not finish")
        # Everything is off again: both gates, the crystal buffer, DMA and its interrupts.
        self.assertEqual(self.word(ENR2) & (GATE_CODEC | GATE_PRC), 0)
        self.assertEqual(self.word(ENR1) & 1, 1)
        self.assertEqual(self.word(self.hxt), 0x55 << 16)
        self.assertEqual((self.rings, self.enabled, self.word(DMA)), ({}, 0, 0))
        self.most = self.word(symbols["codec_stages"])
        return self.word(symbols["sf_exit_status"])

    def test_words_of_the_vendor_tool(self):
        self.assertEqual(EQUALIZER[:10], SIFLI_EQ)

    def test_duplex_and_pll(self):
        for sf57 in (False, True):
            with self.subTest(sf57=sf57):
                self.assertEqual(self.boot(sf57), 0)
                self.check_duplex(sf57)

    def check_duplex(self, sf57):
        # 16 kHz from the crystal, then 44.1 kHz from the tuned and locked PLL.
        clk_dig = 1 << 25 | 2 << 18 if sf57 else 1 << 23
        # Amplifier code 4, and the start-up of the common mode is over.
        adc1 = 2 << 23 | 4 << 18 | (0 if sf57 else 2 << 6)
        self.assertEqual(self.adc, [(1 | 10 << 8, 0x00DEB5C0, adc1)])
        chop = 1 << 5 | 1 << 11
        self.assertEqual(
            self.dac,
            [(4 | 1 << 8, clk_dig | chop), (1 << 7 | 1 << 8, clk_dig | chop | 1 << 13)],
        )
        self.assertEqual(self.tuned, [16, 8, 12, 14, 12, 13, 14])
        self.assertEqual(self.locks, 2)  # The model refuses the first attempt.
        power_up = ["vcm", "amp", "offset", "dac"]
        power_down = ["-dac", "-vcm", "-amp", "-offset"]
        self.assertEqual(self.stages, (power_up + power_down) * 2)
        # Unmuted at 0 dB, -12.5 dB, muted, a request above 0 dB, muted to stop. Then 44.1 kHz.
        # The same for the output without the equalizer.
        self.assertEqual(
            self.volumes, [(6, 0), (3, 11), None, (6, 0)] + [None, (6, 0)] * 2 + [None]
        )
        self.assertEqual(self.mic, [(11, 0)])  # 6 dB
        self.assertEqual(self.streams, ["playback", "capture", "playback", "playback"])
        # The late interrupt starts playback over once.
        self.assertEqual(self.arms, [P_TX0_ENTRY, P_RX0_ENTRY] + [P_TX0_ENTRY] * 3)
        self.assertEqual((self.most, self.timeouts), (16 if sf57 else 10, 1))
        self.assertEqual(self.resets.count(GATE_CODEC), 4)
        self.assertEqual(self.resets.count(GATE_PRC), 4)
        self.assertEqual(self.emptied, 2)

        # The silent ring, a period that fades in, then every frame as written.
        tone = [1000 + i for i in range(80)]
        start = self.played.index(tone[PERIOD])
        self.assertEqual(start % PERIOD, 0)
        self.assertGreaterEqual(start, 3 * PERIOD)
        self.assertEqual(self.played[: start - PERIOD], [0] * (start - PERIOD))
        fade = [tone[i] * i // PERIOD for i in range(PERIOD)]
        self.assertEqual(self.played[start - PERIOD : start], fade)
        self.assertEqual(self.played[start : start + 64], tone[PERIOD:])
        silence = self.late_at - start - 64
        self.assertEqual(self.played[start + 64 : self.late_at], [0] * silence)
        # After the restart the ring is silent before the second tone follows.
        # Drain returns only when the last of the 48 frames has been played.
        after = self.played[self.late_at :]
        again = after.index(tone[PERIOD])
        self.assertEqual(after[: again - PERIOD], [0] * (again - PERIOD))
        self.assertGreaterEqual(again, 3 * PERIOD)
        self.assertEqual(after[again - PERIOD : again + 32], fade + tone[PERIOD:48])

    def test_pll_that_never_locks(self):
        for sf57 in (False, True):
            with self.subTest(sf57=sf57):
                self.assertEqual(self.boot(sf57, unlocked=True), NOT_LOCKED)
                self.assertEqual(self.locks, 8)
                self.assertEqual(self.streams, ["playback", "capture", "playback"])
                self.assertEqual(self.emptied, 1)
                self.assertEqual(len(self.dac), 1)


if __name__ == "__main__":
    unittest.main()
