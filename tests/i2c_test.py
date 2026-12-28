"""Boot the public I2C master API against the SF52 and SF57 polling controllers."""

import os
import struct
import unittest
from pathlib import Path

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import UC_ARM_REG_SP, UC_CPU_ARM_CORTEX_M33

SRAM, RCC, I2C1 = 0x20000000, 0x50000000, 0x5009C000
PORTS = [I2C1 + i * 0x1000 for i in range(4)]
CR, TCR, IER, SR, DBR, LCR, WCR, BMR = 0, 4, 8, 12, 16, 24, 28, 36
ENR1, ENR2 = RCC + 8, RCC + 12
GATES = [(ENR1, 1 << 27), (ENR1, 1 << 28), (ENR2, 1 << 8), (ENR2, 1 << 25)]
# Seed fields outside the standard/fast timing counters to catch full register writes.
LCR_SEED, WCR_SEED = 0xA5A40000, 0x56789A00
RATES = {
    (LCR_SEED | (237 << 9) | 0x1FF, WCR_SEED | 115): 100,
    (LCR_SEED | (57 << 9) | 0x1FF, WCR_SEED | 25): 400,
}


def get(cpu, address):
    return int.from_bytes(cpu.mem_read(address, 4), "little")


def put(cpu, address, value):
    cpu.mem_write(address, struct.pack("<I", value))


class I2cTest(unittest.TestCase):
    def test_all_controllers(self):
        for soc in ("sf32lb52", "sf32lb57"):
            with self.subTest(soc=soc):
                self.boot(soc)

    def boot(self, soc):
        files = runfiles.Create()
        key = f"{os.environ['TEST_WORKSPACE']}/tests/i2c/{soc}/firmware"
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
        cpu.mem_map(0xE000E000, 4096)
        cpu.mem_map(RCC, 4096)
        cpu.mem_map(I2C1, 4 * 4096)
        # Leave unrelated clocks running.
        initial = {ENR1: 1, ENR2: 1}
        for address, value in initial.items():
            put(cpu, address, value)
        for base in PORTS:
            put(cpu, base + IER, 0xFFFF)
            put(cpu, base + LCR, LCR_SEED)
            put(cpu, base + WCR, WCR_SEED)
            put(cpu, base + BMR, 3)  # SDA and SCL are high.

        traffic = [[] for _ in PORTS]
        reply = [None for _ in PORTS]

        def observe(core, _op, address, size, value, _context):
            self.assertEqual(size, 4)
            if address in (RCC, RCC + 4):
                for base, (enr, gate) in zip(PORTS, GATES, strict=True):
                    if enr == address + 8 and value & gate:
                        self.assertTrue(get(core, enr) & gate)
                        put(core, base + CR, 0)
                        put(core, base + IER, 0)
                return
            if address < I2C1:
                # Atomic ESR and ECR set and clear bits in ENR without an RMW.
                enable = address in (RCC + 0x10, RCC + 0x14)
                enr = address - (8 if enable else 16)
                self.assertIn((enr, value), GATES)
                old = get(core, enr)
                put(core, enr, old | value if enable else old & ~value)
                return

            port, offset = divmod(address - I2C1, 4096)
            base = PORTS[port]
            enr, gate = GATES[port]
            self.assertTrue(get(core, enr) & gate)
            if offset in (LCR, WCR):
                self.assertFalse(get(core, base + CR) & 4)  # Retiming requires IUE clear.
            elif offset == SR:
                self.assertEqual(value, 0xDCE0)  # W1C stale events before each byte.
            elif offset == TCR:
                self.assertTrue(all(get(core, p + CR) == 13 for p in PORTS))
                self.assertEqual(get(core, base + IER), 0)
                rate = RATES[get(core, base + LCR), get(core, base + WCR)]
                data = get(core, base + DBR)
                status = 0x40  # TX empty
                if value == 16:  # Master abort
                    data, status = None, 0
                elif value == 3:  # START or repeated START with a fresh address
                    reply[port] = (10 if rate == 400 else 20) if data & 1 else None
                    if data == 0x68 << 1:
                        status |= 0x402  # A missing ACK sets NACK and BED
                    elif data == 0x69 << 1:
                        status = 0  # No completion, exercise the polling limit.
                elif reply[port] is not None:
                    data, status = None, 0x80  # RX full
                    put(core, base + DBR, reply[port])
                    reply[port] += 1
                traffic[port].append((rate, value, data))
                put(core, base + SR, status)
            else:
                self.assertIn(offset, (CR, IER, DBR))

        cpu.hook_add(UC_HOOK_MEM_WRITE, observe, begin=RCC, end=I2C1 + 0x3FFF)
        sp, pc = struct.unpack_from("<II", image)
        cpu.reg_write(UC_ARM_REG_SP, sp)
        cpu.emu_start(pc, 0, timeout=20_000_000, count=40_000_000)
        self.assertEqual(get(cpu, result), 0, "firmware returns the failing tests/i2c/main.c line")
        for address, value in initial.items():
            self.assertEqual(get(cpu, address), value)
        for port, base in enumerate(PORTS):
            with self.subTest(controller=port + 1):
                self.assertEqual(get(cpu, base + CR), 9)
                self.assertEqual(traffic[port], self.expected((0x59 + port) << 1))

    @staticmethod
    def expected(address):
        # (SCL in kHz, TCR, staged TX byte). The last RX byte requests NACK + STOP.
        return [
            (100, 3, 0xD0), (100, 16, None),  # Address NACK and abort
            (100, 3, 0xD2), (100, 16, None),  # Timeout and abort
            (100, 3, address), (100, 1, 0), (100, 1, 0x55), (100, 5, 0x80),
            (400, 3, address), (400, 1, 0), (400, 1, 0x55),
            (400, 3, address | 1), (400, 1, None), (400, 1, None), (400, 13, None),
            (100, 3, address | 1), (100, 1, None), (100, 1, None), (100, 13, None),
        ]


if __name__ == "__main__":
    unittest.main()
