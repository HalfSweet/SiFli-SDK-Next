"""Exercise the resident dual-core NOR image via reset, UART and the boot mailbox."""

import re
import time

from .resources import ConfigError
from .serial57 import CFSR, HFSR, VTOR, connect


def _value(lines, label):
    values = [line.removeprefix(label) for line in lines if line.startswith(label)]
    if len(values) != 1 or not re.fullmatch("[0-9a-fA-F]{8}", values[0]):
        raise ConfigError(f"expected one hexadecimal field {label}")
    return int(values[0], 16)


def _check_controller(lines, mailbox):
    if "LCPU ROM PATCH + RF + IPC OK" not in lines:
        raise ConfigError("missing LCPU boot marker")
    if _value(lines, "HCPU CPUID=") != 0x410FD214:
        raise ConfigError("unexpected HCPU identity")
    request = _value(lines, "IPC challenge=")
    response = _value(lines, "IPC response=")
    lcpu_id = _value(lines, "LCPU CPUID=")
    vtor = _value(lines, "LCPU VTOR=")
    expected = ((request << 7 | request >> 25) & 0xFFFFFFFF) ^ 0x4C435055
    if not request or response != expected or lcpu_id != 0x410FD215 or vtor:
        raise ConfigError("invalid LCPU boot handshake")
    if mailbox != [0x53464231, request, response, lcpu_id, vtor, 0x4C504F4B]:
        raise ConfigError("live mailbox differs from UART handshake")


def check_gatt_boot(lines, name, mailbox):
    """Check the installed peripheral through the point of advertising."""
    _check_controller(lines, mailbox)
    ready, adv = "FREERTOS BLE HOST READY", f"GATT ADV ON {name}"
    if lines.count(ready) != 1 or adv not in lines or lines.index(ready) >= lines.index(adv):
        raise ConfigError("expected BLE Host startup followed by connectable advertising")


def check_boot(lines, name, mailbox, scan_ms):
    """Cross-check the independently observed reply, HCI results and live counter."""
    _check_controller(lines, mailbox)
    if f"LE ADV ON {name}" not in lines:
        raise ConfigError(f"missing LE ADV ON {name}")
    if not _value(lines, "HCI version=") or _value(lines, "HCI manufacturer=") != 0x0A4C:
        raise ConfigError("unexpected controller version or manufacturer")
    reports = _value(lines, "LE scan reports=")
    prefix = "IPC HCI commands="
    counters = [_value([line], prefix) for line in lines if line.startswith(prefix)]
    first = 13 if scan_ms else 8
    if counters != [first, first + 1] or lines.count("SF32LB57-LCD CYCLE OK") != 2:
        raise ConfigError("expected two consecutive HCI checks after advertising started")
    return reports


def run_installed(plan, port, timeout):
    app = plan["images"]["app"]
    hosts = app["instances"]
    beacon = hosts.get("bluetooth", {})
    peripheral = hosts.get("ble_host", {})
    if set(peripheral) == {"peripheral"} and not beacon:
        config = peripheral["peripheral"]["config"]
        marker, expected = f"GATT ADV ON {config['local_name']}", 1
    elif set(beacon) == {"beacon"} and not peripheral:
        config = beacon["beacon"]["config"]
        marker, expected = "SF32LB57-LCD CYCLE OK", 2
    else:
        raise ConfigError("expected either bluetooth.beacon or ble_host.peripheral")
    base = app["code"]["origin"]
    print("Testing installed SF32LB57-LCD BLE firmware by hardware reset. NOR is unchanged.", flush=True)
    with connect(port) as link:
        link.reset_installed(base)
        start = time.monotonic()
        lines = []
        seen = 0
        while time.monotonic() - start < timeout:
            line = link.uart.read_until(b"\n", size=128).decode("ascii", errors="replace").strip()
            if not line:
                continue
            print(f"{time.monotonic() - start:7.3f} {line}", flush=True)
            if "FAIL" in line:
                raise ConfigError(line)
            lines.append(line)
            if line == marker:
                seen += 1
                if seen == expected:
                    break
        if seen < expected:
            raise ConfigError(
                "resident BLE firmware timeout, check the installed image and --timeout"
            )
        # P3=1 follows CYCLE OK by about 5 ms on the same UART. Let the
        # console finish before entering the binary debug protocol.
        time.sleep(0.04)
        link.enter()
        vtor, cfsr, hfsr = (link.read(reg) for reg in (VTOR, CFSR, HFSR))
        if (vtor, cfsr, hfsr) != (base, 0, 0):
            raise ConfigError(f"HCPU VTOR={vtor:#x}, CFSR={cfsr:#x}, HFSR={hfsr:#x}")
        mailbox = [link.read(0x2007FC00 + i * 4) for i in range(6)]
        if peripheral:
            check_gatt_boot(lines, config["local_name"], mailbox)
            result = f"GATT advertising started for {config['local_name']}"
        else:
            reports = check_boot(lines, config["local_name"], mailbox, config["scan_ms"])
            result = f"{reports} LE reports"
        print(f"PASS · live LCPU mailbox matched · {result} · VTOR={base:#x} · CFSR=HFSR=0")
