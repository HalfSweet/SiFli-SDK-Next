"""Run the linked UART service callbacks on a simulated M33 with a synthetic peer."""

import os
import struct
import unittest
from pathlib import Path
from uuid import UUID

from elftools.elf.elffile import ELFFile
from python.runfiles import runfiles
from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc
from unicorn.arm_const import (
    UC_ARM_REG_LR,
    UC_ARM_REG_PC,
    UC_ARM_REG_R0,
    UC_ARM_REG_R1,
    UC_ARM_REG_R2,
    UC_ARM_REG_R3,
    UC_ARM_REG_SP,
    UC_CPU_ARM_CORTEX_M33,
)

FILES = runfiles.Create()
FLASH, RAM = 0x12020000, 0x20000000
CONN, BUF, STACK = RAM + 0x6DC00, RAM + 0x6E400, RAM + 0x6FB00
ARGS = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
NVS_NOT_FOUND = 9


def artifact(filename, product="examples/sf32lb57_lcd_gatt"):
    return Path(FILES.Rlocation(f"{os.environ['TEST_WORKSPACE']}/{product}/{filename}"))


class GattTest(unittest.TestCase):
    def setUp(self):
        self.load("examples/sf32lb57_lcd_gatt")

    def load(self, product):
        cpu = self.cpu = Uc(UC_ARCH_ARM, UC_MODE_MCLASS | UC_MODE_THUMB)
        cpu.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_M33)
        cpu.mem_map(FLASH, 0x40000)
        cpu.mem_map(RAM, 0x70000)
        with artifact("firmware_app.elf", product).open("rb") as stream:
            elf = ELFFile(stream)
            symbols = elf.get_section_by_name(".symtab")
            self.sym = {s.name: s["st_value"] for s in symbols.iter_symbols()}
            for section in (".text", ".data"):
                data = elf.get_section_by_name(section)
                cpu.mem_write(data["sh_addr"], data.data())
            attrs = symbols.get_symbol_by_name("attr_uart_service")[0]
            self.assertEqual(attrs["st_size"], 6 * 20)
            self.rx = attrs["st_value"] + 2 * 20
            self.tx = attrs["st_value"] + 4 * 20
        self.mtu = 23
        self.subscribed = False
        self.notifications = []
        self.notify_result = 0
        for name in (
            "bt_gatt_get_mtu",
            "bt_gatt_is_subscribed",
            "bt_gatt_notify_cb",
            "sf_log_write",
        ):
            addr = self.sym[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, self.peer, name, begin=addr, end=addr)

    def peer(self, cpu, _addr, _size, name):
        result = 0
        if name == "bt_gatt_get_mtu":
            result = self.mtu
        elif name == "bt_gatt_is_subscribed":
            self.assertEqual(cpu.reg_read(UC_ARM_REG_R1), self.tx)
            self.assertEqual(cpu.reg_read(UC_ARM_REG_R2), 1)
            result = int(self.subscribed)
        elif name == "bt_gatt_notify_cb":
            params = cpu.reg_read(UC_ARM_REG_R1)
            attr, data, size = struct.unpack("<IIH", cpu.mem_read(params + 4, 10))
            self.assertEqual(attr, self.tx)
            self.notifications.append(bytes(cpu.mem_read(data, size)))
            result = self.notify_result
        cpu.reg_write(UC_ARM_REG_R0, result & 0xFFFFFFFF)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def call(self, name, *args):
        cpu = self.cpu
        for reg, arg in zip(ARGS, args):
            cpu.reg_write(reg, arg)
        cpu.mem_write(STACK, struct.pack("<II", *(args[4:] + (0, 0))[:2]))
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, FLASH | 1)
        cpu.emu_start(self.sym[name], FLASH, count=100000)
        self.assertEqual(cpu.reg_read(UC_ARM_REG_PC), FLASH)
        value = cpu.reg_read(UC_ARM_REG_R0)
        return value if value < 1 << 31 else value - (1 << 32)

    def write(self, payload, offset=0, flags=0):
        self.cpu.mem_write(BUF, payload)
        return self.call("write_rx", CONN, self.rx, BUF, len(payload), offset, flags)

    def read(self, offset=0):
        self.cpu.mem_write(BUF, b"\xa5" * 256)
        length = self.call("read_tx", CONN, self.tx, BUF, 256, offset)
        self.assertGreaterEqual(length, 0)
        return bytes(self.cpu.mem_read(BUF, length))

    def test_image_and_registry_layout(self):
        for name in ("ftab.bin", "bootloader.bin", "lcpu.bin"):
            expected = artifact(name, "examples/sf32lb57_lcd_ble").read_bytes()
            self.assertEqual(artifact(name).read_bytes(), expected)
        app = artifact("app.bin").read_bytes()
        self.assertEqual(app.count(artifact("lcpu.bin").read_bytes()), 1)
        for sym in ("vTaskStartScheduler", "bt_enable", "bt_conn_init", "bt_gatt_notify_cb"):
            self.assertIn(sym, self.sym)
        for sym in (
            "malloc",
            "pvPortMalloc",
            "sf_ble_beacon_start",
            "rt_thread_create",
            "bt_keys_get_addr",
            "sf_nvs_open",
        ):
            self.assertNotIn(sym, self.sym)
        self.assertNotEqual(self.sym["LCPU2HCPU_IRQHandler"], self.sym["Default_Handler"])
        for kind, item in (
            ("bt_conn_cb", "bt_conn_cb_callbacks"),
            ("bt_gatt_service_static", "uart_service"),
            ("net_buf_pool", "hci_rx_pool"),
        ):
            start, end = [self.sym[f"_{kind}_list_{suffix}"] for suffix in ("start", "end")]
            self.assertTrue(start <= self.sym[item] < end)
            self.assertEqual(start >= RAM, kind == "net_buf_pool")
        self.assertLess(
            self.sym["_bt_l2cap_fixed_chan_list_start"], self.sym["_bt_l2cap_fixed_chan_list_end"]
        )
        self.assertLess(self.sym["__sf_heap_start"], CONN)
        for last_digit in (1, 2, 3):
            uuid = UUID(f"6e40000{last_digit}-b5a3-f393-e0a9-e50e24dcca9e")
            self.assertIn(uuid.bytes[::-1], app)

    def test_subscriptions_mtu_and_reconnect(self):
        self.assertEqual(self.read(), b"")
        self.assertEqual(self.write(b"no notification"), 15)
        self.assertEqual(self.read(3), b"notification")
        self.assertFalse(self.notifications)
        self.subscribed = True
        small = bytes(range(20))
        self.assertEqual(self.write(small), 20)
        self.assertEqual(self.write(small + b"x"), -0x0D)
        self.assertEqual(self.read(), small)
        self.mtu = 247
        large = bytes(range(243)) + b"\xff"
        self.assertEqual(self.write(large, flags=2), 244)
        self.assertEqual(self.write(large + b"x"), -0x0D)
        self.assertEqual(self.write(b"bad", offset=1), -0x07)
        self.assertEqual(self.write(b"bad", flags=1), -0x06)
        self.assertEqual(self.notifications, [small, large])
        self.assertEqual(self.read(), large)
        self.notify_result = -12
        self.assertEqual(self.write(b"queue full"), -0x11)
        self.assertEqual(self.read(), large)
        self.call("disconnected", CONN, 0x13)
        self.assertEqual(self.read(), b"")

    def restart_with(self, store):
        """Boot the bonds preset over a synthetic NVS that outlives the RAM."""
        self.load("tests/sf32lb57_lcd_gatt_bonds")

        def nvs(cpu, _addr, _size, name):
            _, key, value, size = [cpu.reg_read(reg) for reg in ARGS]
            result = 0
            if name == "sf_nvs_next":
                index = struct.unpack("<I", cpu.mem_read(key, 4))[0]
                if index < len(store):
                    entry, data = sorted(store.items())[index]
                    stored = struct.unpack("<I", cpu.mem_read(cpu.reg_read(UC_ARM_REG_SP) + 4, 4))
                    cpu.mem_write(key, struct.pack("<I", index + 1))
                    cpu.mem_write(value, entry.encode() + b"\0")
                    cpu.mem_write(size, data)
                    cpu.mem_write(stored[0], struct.pack("<I", len(data)))
                else:
                    result = NVS_NOT_FOUND
            else:
                entry = bytes(cpu.mem_read(key, 32)).split(b"\0")[0].decode()
                if name == "sf_nvs_set":
                    store[entry] = bytes(cpu.mem_read(value, size))
                elif store.pop(entry, None) is None:
                    result = NVS_NOT_FOUND
            cpu.reg_write(UC_ARM_REG_R0, result)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

        for name in ("sf_nvs_next", "sf_nvs_set", "sf_nvs_erase"):
            addr = self.sym[name] & ~1
            self.cpu.hook_add(UC_HOOK_CODE, nvs, name, begin=addr, end=addr)
        self.assertEqual(self.call("sf_host_store_open", 1), 0)
        self.assertEqual(self.call("settings_subsys_init"), 0)

    def test_bonds_survive_a_restart(self):
        store = {}
        self.restart_with(store)
        self.assertNotIn("malloc", self.sym)
        # Pairing stalls unless the Host handles the controller's P-256 events.
        self.assertIn("bt_hci_evt_le_pkey_complete", self.sym)
        peer = b"\x01" + bytes.fromhex("665544332211")
        record = bytes(range(1, 53))
        self.cpu.mem_write(BUF, peer)
        bond = self.call("bt_keys_get_addr", 0, BUF)
        # The stored part of struct bt_keys follows its identity, address and state.
        self.cpu.mem_write(bond + 12, record)
        self.assertEqual(self.call("bt_keys_store", bond), 0)
        self.assertEqual(store, {"bt/keys/1122334455661": record})

        self.restart_with(store)
        self.cpu.mem_write(BUF, b"bt/keys\0")
        self.assertEqual(self.call("settings_load_subtree", BUF), 0)
        self.cpu.mem_write(BUF, peer)
        bond = self.call("bt_keys_find_addr", 0, BUF)
        self.assertEqual(bytes(self.cpu.mem_read(bond + 12, len(record))), record)
        self.call("bt_keys_clear", bond)
        self.assertFalse(store)


if __name__ == "__main__":
    unittest.main()
