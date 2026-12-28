"""Generate heap descriptors and DMA permissions from the same placements."""

def _masters(names):
    return " | ".join(["SF_MEM_MASTER_" + name.upper() for name in names]) or "0"

def dma_grants(image):
    """Only expose external DMA windows after both hardware stages succeed."""
    grants = image.get("dma_grants", [])
    if not grants and "memory" not in image["components"] and "dma" not in image["components"]:
        return []
    lines = ['#include "components/memory/regions.h"']
    if any([g["external"] for g in grants]):
        lines.extend([
            '#include "components/mpu/mpu.h"',
            '#include "components/psram/psram.h"',
            "static bool sf_external_ready(void) { return sf_psram_ready() && sf_mpu_ready(); }",
        ])
    lines.append("const sf_mem_dma_span_t sf_mem_dma_spans[] = {")
    for grant in grants:
        lines.append("    {0x%xU, 0x%xU, %s, %s, %s, 0x%xU}," % (
            grant["base"],
            grant["size"],
            "true" if grant["writable"] else "false",
            "sf_external_ready" if grant["external"] else "NULL",
            _masters(grant["masters"]),
            grant["bus_offset"],
        ))
    return lines + ["    {0},", "};"]

def memory_bindings(instances):
    """Try internal heaps, write-back banks and then uncached banks."""
    if not instances:
        return []
    lines = ['#include "components/memory/memory.h"']
    internal = []
    cached = []
    uncached = []
    for name in sorted(instances):
        cfg = instances[name]["config"]
        pool = instances[name]["placement"]
        size = "%sU" % pool["size"]
        if "base" in pool:
            arena = "(void *)0x%xU" % pool["base"]
            caps = "SF_MEM_EXTERNAL"
            group = uncached
            if pool["cache"] == "write_back":
                caps += " | SF_MEM_CACHEABLE"
                group = cached
        else:
            if pool["size"] == "auto":
                # The linker script ends this heap at the main stack.
                arena = "__sf_heap_start"
                size = "(size_t)__sf_heap_size"
                lines.append("extern unsigned char __sf_heap_start[], __sf_heap_size[];")
            else:
                arena = "sf_arena_" + name
                lines.append('static _Alignas(max_align_t) unsigned char %s[%s] __attribute__((section(".sf_heap")));' % (arena, size))
            caps = "SF_MEM_INTERNAL"
            group = internal
        if pool["masters"]:
            caps += " | SF_MEM_DMA"
        group.append('    {.base=%s, .size=%s, .caps=%s, .name="%s", .allocator=%s, .masters=%s, .reserved=%s},' % (
            arena,
            size,
            caps,
            name,
            '"%s"' % cfg["allocator"] if "allocator" in cfg else "NULL",
            _masters(pool["masters"]),
            "true" if pool["reserved"] else "false",
        ))
    return lines + [
        "const sf_mem_region_t sf_heap_regions[] = {",
    ] + internal + cached + uncached + [
        "};",
        "const size_t sf_heap_region_count = sizeof(sf_heap_regions) / sizeof(sf_heap_regions[0]);",
    ]
