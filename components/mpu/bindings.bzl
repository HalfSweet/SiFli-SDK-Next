"""Emit a complete Armv8-M MPU map for the image."""

def mpu_bindings(instances):
    """The controller claim allows one policy per core."""
    if not instances:
        return []
    policy = instances.values()[0]
    return [
        '#include "components/mpu/mpu.h"',
        "const sf_mpu_region_t sf_mpu_regions[] = {",
    ] + [
        "    {0x%xU, 0x%xU, SF_MPU_%s}," % (r["base"], r["size"], r["attr"].upper())
        for r in policy["regions"]
    ] + [
        "};",
        "const size_t sf_mpu_region_count = sizeof(sf_mpu_regions) / sizeof(sf_mpu_regions[0]);",
        "const bool sf_mpu_dcache = %s;" % ("true" if policy["config"]["data_cache"] else "false"),
    ]
