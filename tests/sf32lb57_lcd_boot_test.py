"""Start BL2 exactly where the SF32LB57 ROM copies it. Stop at the XIP BSP."""

import io
import json
import os
import struct
import unittest
import zlib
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
    UC_ARM_REG_MSP,
    UC_ARM_REG_PRIMASK,
    UC_ARM_REG_PSP,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

from components.ftab.generate import generate_ftab_binary
from tools.pack import digest, load_image, seal

BASE, BL, APP, BL_RAM = 0x12000000, 0x12010000, 0x12020000, 0x20020000

# Generated independently with SiFli-SDK 9281c03b3 tools/build/gen_ftab.py
# and SiliconSchema b9b67b92 using the effective SF32LB57-LCD partition table.
REFERENCE = "cd1221331d92de870be2e228ea9e4d23dac8803c752853d46f4e0d4b9c0f4443"


def artifact(name):
    key = f"{os.environ['TEST_WORKSPACE']}/examples/sf32lb57_lcd_flash/{name}"
    return Path(runfiles.Create().Rlocation(key)).read_bytes()


class BootTest(unittest.TestCase):
    def test_flash_table(self):
        plan = json.loads(artifact("firmware.plan.json"))
        layout = json.loads(artifact("flash.json"))
        self.assertEqual(plan["ptab"]["source"], "components/boards/sf32lb57-lcd/ptab.yaml")
        self.assertEqual(plan["ptab"]["overlays"], ["ptab.overlay.yaml"])
        self.assertEqual(plan["images"]["app"]["ram"]["origin"], BL_RAM)
        self.assertIn(b"bootloader_ram_data", artifact("generated/ptab.yaml"))
        self.assertEqual(plan["ptab"]["version"], 3)
        self.assertEqual(set(layout["files"]), {"ftab.bin", "bootloader.bin", "app.bin"})
        payloads = {}
        for name, address in [("app", APP), ("bootloader", BL), ("ftab", BASE)]:
            raw = artifact(name + ".bin")
            self.assertEqual(
                layout["files"][name + ".bin"],
                {"address": address, "length": len(raw), "sha256": digest(raw)},
            )
            if name != "ftab":
                linked, _ = load_image(
                    name, plan["images"][name], artifact("firmware_" + name + ".elf")
                )
                self.assertEqual(raw, linked)
                payloads[name] = raw
        table = artifact("ftab.bin")
        self.assertEqual(digest(table), REFERENCE)
        self.assertEqual(generate_ftab_binary(plan["ptab"], payloads), table)
        self.assertEqual(len(table), 0x2C10)
        self.assertEqual(struct.unpack_from("<I", table)[0], 0x53454346)
        self.assertEqual(struct.unpack_from("<4I", table, 0x34), (BL, 65536, BL_RAM, 0))
        self.assertEqual(struct.unpack_from("<4I", table, 0x44), (APP, 0x700000, APP, 0))
        self.assertEqual(
            struct.unpack_from("<4I", table, 0x2C00),
            (0xFFFFFFFF, 0x12001200, 0x12001400, 0xFFFFFFFF),
        )
        for slot, capacity in [(0x1200, 0x10000), (0x1400, 0x700000), (0x1C00, 0x700000)]:
            self.assertEqual(struct.unpack_from("<IHH", table, slot), (capacity, 512, 2))
        for name in ("bootloader", "app"):
            with self.assertRaisesRegex(ValueError, "vectors"):
                generate_ftab_binary(
                    plan["ptab"], {**payloads, name: bytes(8) + payloads[name][8:]}
                )
        with self.assertRaisesRegex(ValueError, "invalid image size"):
            generate_ftab_binary(plan["ptab"], {**payloads, "bootloader": bytes(0x10004)})
        # The writer also accepts resolved tables directly. Reject truncation
        # before storing anything in a 32-bit wire field.
        table_part = plan["ptab"]["partitions"]["flash_table"]
        table_part["address"] = 0xFFFFF000
        with self.assertRaisesRegex(ValueError, "ROM address space"):
            generate_ftab_binary(plan["ptab"], payloads)
        table_part.update(address=BASE, size=len(table) - 1)
        with self.assertRaisesRegex(ValueError, "ftab exceeds"):
            generate_ftab_binary(plan["ptab"], payloads)

    def test_changed_image_of_one_length_has_another_crc32(self):
        # sftool skips a file whose CRC-32 matches the NOR.
        app = artifact("app.bin")
        changed = bytearray(app)
        changed[32:44] = bytes(12)
        changed[-1] ^= 1
        sealed = seal("app", bytes(changed), len(app))
        self.assertNotEqual(zlib.crc32(sealed), zlib.crc32(app))

    def test_handoff(self):
        for corrupt in (
            None,
            APP,
            APP + 4,
            APP + 36,  # sealed length
            APP + 40,  # CRC-32
            APP + len(artifact("app.bin")) - 4,
            BASE,
            BASE + 4,  # table base
            BASE + 8,  # table capacity
            BASE + 0x2C08,
            BASE + 0x1400,
            BASE + 0x1404,
            BASE + 0x44,
            BASE + 0x48,
            BASE + 0x4C,
        ):
            with self.subTest(corrupt=corrupt):
                cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
                cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
                cpu.mem_map(BASE, 0x30000)
                cpu.mem_map(0x20000000, 0x80000)
                cpu.mem_map(0x50000000, 0x100000)
                # HXT48 feeds HCLK and is ready. DLL2 locks at once.
                cpu.mem_write(0x50000020, struct.pack("<I", 0x1001))
                cpu.mem_write(0x50000030, struct.pack("<I", 1 << 31))
                cpu.mem_write(0x500C0008, struct.pack("<I", 0xC0000007))
                cpu.mem_map(0xE000E000, 4096)
                bl = artifact("bootloader.bin")
                cpu.mem_write(BASE, artifact("ftab.bin"))
                cpu.mem_write(BL, bl)
                cpu.mem_write(APP, artifact("app.bin"))
                # Model a v3 ROM transfer of the complete bootloader partition,
                # including the unprogrammed tail after the short binary.
                length = int.from_bytes(cpu.mem_read(BASE + 0x1200, 4), "little")
                cpu.mem_write(BL + len(bl), b"\xff" * (length - len(bl)))
                cpu.mem_write(BL_RAM, bytes(cpu.mem_read(BL, length)))
                cpu.mem_write(0x5008401C, struct.pack("<I", 0xC0))
                if corrupt is not None:
                    # A valid stack for the BSP default is wrong for this overlay.
                    value = 0x2006FB00 if corrupt == APP else 0
                    cpu.mem_write(corrupt, struct.pack("<I", value))
                log = bytearray()
                cpu.hook_add(
                    UC_HOOK_MEM_WRITE,
                    lambda c, o, a, s, v, u, log=log: log.append(v),
                    begin=0x50084028,
                    end=0x50084028,
                )
                # The entire app RAM region still contains BL2 code and erased
                # flash bytes. Startup must replace it only after the handoff.
                self.assertEqual(cpu.mem_read(BL_RAM, len(bl)), bl)
                app_stack, app_pc = struct.unpack_from("<II", artifact("app.bin"))
                handoff = []
                cpu.hook_add(
                    UC_HOOK_CODE,
                    lambda c, a, s, v, handoff=handoff: handoff.append(
                        (c.reg_read(UC_ARM_REG_MSP), c.reg_read(UC_ARM_REG_PRIMASK))
                    ),
                    begin=app_pc & ~1,
                    end=app_pc & ~1,
                )
                app = ELFFile(io.BytesIO(artifact("firmware_app.elf")))
                symbols = app.get_section_by_name(".symtab")
                start = symbols.get_symbol_by_name("sf_prepare_memory")[0]["st_value"] & ~1
                cpu.hook_add(UC_HOOK_CODE, lambda c, a, s, v: c.emu_stop(), begin=start, end=start)
                stack, pc = struct.unpack_from("<II", bl)
                cpu.reg_write(UC_ARM_REG_SP, stack)
                cpu.emu_start(pc, 0, timeout=10_000_000, count=3_000_000)
                vtor = int.from_bytes(cpu.mem_read(0xE000ED08, 4), "little")
                self.assertIn(b"| BL2 | ptab v3", log)
                self.assertEqual(vtor, BL_RAM if corrupt else APP)
                cpacr = int.from_bytes(cpu.mem_read(0xE000ED88, 4), "little")
                self.assertEqual(cpacr & 0xF00000, 0xF00000)
                self.assertEqual(b"INVALID APP" in log, corrupt is not None)
                self.assertEqual(handoff, [] if corrupt else [(app_stack, 1)])
                if corrupt is None:
                    self.assertEqual(cpu.reg_read(UC_ARM_REG_PSP), app_stack)
                    self.assertEqual(cpu.reg_read(UC_ARM_REG_PRIMASK), 1)
                    # Startup enables the I-cache for every image that runs from NOR.
                    ccr = int.from_bytes(cpu.mem_read(0xE000ED14, 4), "little")
                    self.assertTrue(ccr & (1 << 17))
                    data = app.get_section_by_name(".data")
                    self.assertEqual(cpu.mem_read(data["sh_addr"], data["sh_size"]), data.data())

                    # _set_tls installs the initial Arm thread pointer after
                    # zeroing BSS. No other BSS word should have changed.
                    bss = app.get_section_by_name(".bss")
                    (pointer,) = symbols.get_symbol_by_name("__tls")
                    self.assertEqual(pointer["st_shndx"], app.get_section_index(".bss"))
                    self.assertEqual(pointer["st_size"], 4)
                    offset = pointer["st_value"] - bss["sh_addr"]
                    self.assertTrue(0 <= offset <= bss["sh_size"] - 4)
                    (tls,) = app.iter_segments("PT_TLS")
                    expected = bytearray(bss["sh_size"])
                    thread_pointer = tls["p_vaddr"] - max(8, tls["p_align"])
                    struct.pack_into("<I", expected, offset, thread_pointer)
                    self.assertEqual(cpu.mem_read(bss["sh_addr"], bss["sh_size"]), expected)


if __name__ == "__main__":
    unittest.main()
