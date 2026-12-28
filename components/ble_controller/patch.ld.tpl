/* SF32LB57 ROM calls this hook with its own stack. No reset vector or CRT. */
ENTRY(sf57_patch_entry)
MEMORY { PATCH (rx) : ORIGIN = @CODE_BASE@, LENGTH = @CODE_SIZE@ }
SECTIONS
{
    .text : {
        LONG(0x48434150)
        LONG(0x0b)
        LONG(sf57_patch_entry | 1)
        KEEP(*(.vendor_patch))
        /* The pinned vendor blob writes its state at 0x20410a84 and
         * 0x20410ac0. Reserve its entire first page including zero-fill. */
        FILL(0)
        . = ABSOLUTE(ORIGIN(PATCH) + 0x1000);
        KEEP(*(.text.sf57_patch_entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > PATCH
    .unexpected : { *(.data .data.* .bss .bss.* COMMON) } > PATCH
    ASSERT(SIZEOF(.unexpected) == 0, "LCPU ROM extension cannot own writable globals")
    ASSERT(vendor_patch == ORIGIN(PATCH) + 12, "misplaced SiFli ROM patch")
    /DISCARD/ : { *(.comment .ARM.exidx*) }
}
