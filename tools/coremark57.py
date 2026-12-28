"""Validate SF32LB57-LCD CoreMark against the requested build and independent host timing."""

from .config import ConfigError
from .serial57 import CCR, CFSR, CSR, HFSR, VTOR, connect, read_console, verify_dll1

HCLK_HZ = 240_000_000  # examples/sf32lb57_lcd_coremark/main.c sets it.
DLL2CR, MPI2_PSCLR, MPI3_PSCLR = 0x50000030, 0x5004200C, 0x5004300C
# NOR window: controller, shift of its source in CSR, divider register and DLL2 divider.
NOR_CLOCKS = {0x12: ("MPI2", 6, MPI2_PSCLR, 3), 0x14: ("MPI3", 8, MPI3_PSCLR, 4)}


def check_result(image, lines, elapsed, toolchain):
    """The target checks all CRCs. Independently guard the inputs and counter range."""
    instances = image["instances"]["coremark"]
    if len(instances) != 1:
        raise ConfigError("expected one CoreMark instance")
    (benchmark,) = instances.values()
    config = benchmark["config"]
    hz = HCLK_HZ
    # A reset-only run may find firmware from an older SDK in the same NOR slot.
    compiler = {"gcc": "GCC 14.2.1", "atfe": "ATfE Clang 23.1.0"}[toolchain]
    flags = f"-{config['optimization']} -mcpu=cortex-m33 -mthumb -mfpu=fpv5-sp-d16 -mfloat-abi=hard"

    fields = {}
    for line in lines:
        key, sep, val = line.partition(":")
        if sep:
            fields.setdefault(key.strip(), []).append(val.strip())

    versions = fields.get("Compiler version", [])
    if (
        fields.get("HCPU clock (Hz)", []) != [str(hz)]
        or fields.get("Iterations", []) != [str(config["iterations"])] * 2
        or fields.get("Compiler flags", []) != [flags] * 2
        or len(versions) != 2
        or any(v != compiler and not v.startswith(compiler + " ") for v in versions)
    ):
        raise ConfigError(
            "CoreMark clock, compiler, flags or iterations differ from the requested product"
        )
    if (
        fields.get("seedcrc", []) != ["0xe9f5", "0x18f2"]
        or sum(line.startswith("Correct operation validated.") for line in lines) != 2
        or lines[-1] != "SF32LB57-LCD PASS"
    ):
        raise ConfigError("expected validated performance and validation seeds and SF32LB57-LCD PASS")
    ticks = fields.get("Total ticks", [])
    if len(ticks) != 2 or any(not t.isdecimal() or not 10 * hz <= int(t) < 2**32 for t in ticks):
        raise ConfigError("expected two CoreMark intervals of at least 10 seconds")
    # UART and ROM startup take well under one second. A lost counter wrap adds 17.9 s.
    duration = sum(map(int, ticks)) / hz
    if abs(elapsed - duration) > 1:
        raise ConfigError(
            f"host elapsed {elapsed:.3f} s differs from DWT {duration:.3f} s, check for counter wrap"
        )


def verify_xip(link, image):
    base = image["code"]["origin"]
    vtor, cfsr, hfsr = (link.read(reg) for reg in (VTOR, CFSR, HFSR))
    if (vtor, cfsr, hfsr) != (base, 0, 0):
        raise ConfigError(f"HCPU VTOR={vtor:#x}, CFSR={cfsr:#x}, HFSR={hfsr:#x}")
    verify_dll1(link)
    name, shift, divider, ratio = NOR_CLOCKS[base >> 24]
    clock = f"{name} {288 // ratio} MHz"
    csr, dll, div, ccr = (link.read(a) for a in (CSR, DLL2CR, divider, CCR))
    if csr >> shift & 3 != 2 or dll & 0x8000603D != 0x8000202D or div & 0xFF != ratio:
        raise ConfigError(
            f"expected {clock} from DLL2, CSR={csr:#x}, DLL2CR={dll:#x}, PSCLR={div:#x}"
        )
    policy = image["instances"].get("mpu")
    data_cache = bool(policy and next(iter(policy.values()))["config"]["data_cache"])
    mpu = link.read(0xE000ED94)
    if (ccr >> 16) & 3 != 2 + int(data_cache) or (policy and mpu & 5 != 5):
        raise ConfigError(f"unexpected NOR cache policy, CCR={ccr:#x}, MPU_CTRL={mpu:#x}")
    print(
        f"{clock} · DLL2CR={dll:#010x} · PSCLR={div:#x} · CCR={ccr:#x} · MPU_CTRL={mpu:#x} · VTOR={vtor:#x} · CFSR=HFSR=0"
    )


def run_xip(image, port, timeout, toolchain):
    base = image["code"]["origin"]
    if not image["xip"]:
        raise ConfigError("expected an SF32LB57-LCD CoreMark XIP image")
    print("Testing installed SF32LB57-LCD CoreMark by hardware reset. NOR is unchanged.", flush=True)
    with connect(port) as link:
        link.reset_installed(base)
        lines, elapsed = read_console(link, timeout)
        if not lines or lines[-1] != "SF32LB57-LCD PASS":
            raise ConfigError(
                f"missing SF32LB57-LCD PASS within {timeout} s, check the installed image and --timeout"
            )
        link.enter()
        verify_xip(link, image)
        if f"SiFli SDK Next | SF32LB57-LCD FLASH | XIP {base:#x}" not in lines:
            raise ConfigError("missing SF32LB57-LCD XIP startup banner")
        check_result(image, lines, elapsed, toolchain)
        print(f"PASS · CoreMark XIP · {elapsed:.3f} s elapsed")
