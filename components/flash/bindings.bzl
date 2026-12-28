"""Generate the partition table behind sf_flash_open() from the product's ptab."""

def flash_partitions(plan, image):
    """Emit one row per NOR partition, with the role that decides write access.

    Args:
        plan: Resolved product plan.
        image: The image to link.

    Returns:
        C definitions, or nothing for an image without the flash component.
    """
    if "flash" not in image["components"]:
        return []
    table = plan["ptab"]
    if table["size"] > 16 * 1024 * 1024:
        # The driver sends commands with three address bytes.
        fail("The flash component supports a boot NOR of up to 16 MiB")
    special = {}
    if "ota" in table:
        # Without a second slot the application partition is never writable.
        special = {
            table["bindings"]["app"]: "SF_FLASH_APP_A",
            table["ota"]["app"]: "SF_FLASH_APP_B",
            table["ota"]["data"]: "SF_FLASH_OTA_DATA",
        }
    rows = []
    for name in table["order"]:
        part = table["partitions"][name]
        if part["memory_type"] != "nor":
            continue
        role = special.get(name, "SF_FLASH_SYSTEM")
        if name not in special and part["type"] == "data" and part.get("subtype") != "calibration":
            role = "SF_FLASH_DATA"
        rows.append('    {"%s", 0x%xU, 0x%xU, %s},' % (name, part["offset"], part["size"], role))
    return [
        '#include "components/flash/partitions.h"',
        "const uint32_t sf_flash_base = 0x%xU;" % table["base"],
        "const struct sf_flash_partition sf_flash_partitions[] = {",
    ] + rows + [
        "};",
        "const size_t sf_flash_partition_count = %d;" % len(rows),
    ]
