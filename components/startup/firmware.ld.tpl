ENTRY(Reset_Handler)
EXTERN(errno)

/* CMSIS startup calls _start after the copy and zero tables. */
PROVIDE(_start = sf_entry);

MEMORY
{
    CODE (rx)  : ORIGIN = @CODE_BASE@, LENGTH = @CODE_SIZE@
    RAM  (rwx) : ORIGIN = @RAM_BASE@,  LENGTH = @RAM_SIZE@
    RETAINED (rw) : ORIGIN = @RETAINED_BASE@, LENGTH = @RETAINED_SIZE@
}

/* GNU ld marks synthetic LONG tables writable unless forced read-only.
 * Declare the load permissions explicitly for both GNU ld and LLD. */
PHDRS
{
    code PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
    tls PT_TLS FLAGS(4);
}

SECTIONS
{
    .text : {
        KEEP(*(.vectors))
        ASSERT(. == ORIGIN(CODE) + 1024, "expected a 256-entry Cortex-M vector table");
        KEEP(*(.text.Reset_Handler))
        *(.text .text.*)
        *(.rodata .rodata.*)
@ROM_LISTS@
        . = ALIGN(4);
    } > CODE :code
    /* Startup calls these in address order after memory setup. */
    .init_array : {
        . = ALIGN(4);
        __preinit_array_start = .;
        KEEP(*(.preinit_array))
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
        KEEP(*(.init_array))
        __init_array_end = .;
    } > CODE :code
    .ARM.exidx : { *(.ARM.exidx*) } > CODE :code
    /* The CMSIS tables count words, including a possible zero-length range. */
    .copy.table : {
        __copy_table_start__ = .;
        LONG(LOADADDR(.data))
        LONG(ADDR(.data))
        LONG(SIZEOF(.data) / 4)
        __copy_table_end__ = .;
    } > CODE :code
    .zero.table : {
        __zero_table_start__ = .;
        LONG(ADDR(.bss))
        LONG(SIZEOF(.bss) / 4)
        __zero_table_end__ = .;
    } > CODE :code
    .data : {
        /* Code that runs while the NOR it was loaded from is unavailable. */
        *(.ramfunc .ramfunc.*)
        *(.data .data.*)
@RAM_LISTS@
        . = ALIGN(8);
    } > RAM AT> CODE :data
    /* Picolibc uses the initialized template in CODE for every new task.
     * The first instance serves startup, bare metal and pre-kernel calls. */
    .tdata : AT(LOADADDR(.data) + ADDR(.tdata) - ADDR(.data)) {
        *(.tdata .tdata.* .gnu.linkonce.td.*)
        . = ALIGN(8);
    } > RAM :data :tls
    .tbss (NOLOAD) : AT(LOADADDR(.data) + ADDR(.tbss) - ADDR(.data)) {
        *(.tbss .tbss.* .gnu.linkonce.tb.*)
    } > RAM :tls

    __tls_base = ADDR(.tdata);
    __tls_align = MAX(ALIGNOF(.tdata), ALIGNOF(.tbss));
    __tdata_source = LOADADDR(.tdata);
    __tdata_size = SIZEOF(.tdata);
    __tbss_offset = ADDR(.tbss) - __tls_base;
    __tbss_size = SIZEOF(.tbss);
    __tls_size = __tbss_offset + __tbss_size;
    __arm32_tls_tcb_offset = MAX(8, __tls_align);
    PROVIDE(__sf_errno_tpoff = errno - __tls_base + __arm32_tls_tcb_offset);

    .bss (NOLOAD) : AT(LOADADDR(.data) + ADDR(.bss) - ADDR(.data)) {
        /* TLS NOBITS does not advance the ordinary RAM location counter. */
        . = MAX(., ADDR(.tbss) + SIZEOF(.tbss));
        *(.bss .bss.* COMMON)
        . = ALIGN(8);
    } > RAM :data
    /* The allocator constructs its own metadata. Leave heap contents out of
     * both the firmware payload and the startup zero table. */
    .heap (NOLOAD) : AT(LOADADDR(.data) + ADDR(.heap) - ADDR(.data)) {
        *(.sf_heap)
        . = ALIGN(8);
        __sf_heap_start = .;
    } > RAM :data
    /* Startup neither loads nor clears this window. */
    .retained (NOLOAD) : { KEEP(*(.sf_retained)) } > RETAINED :NONE
    __StackTop = ORIGIN(RAM) + LENGTH(RAM);
    /* A heap of size auto takes the RAM between static data and the main stack.
     * Otherwise the main stack takes it. */
    __StackLimit = @AUTO_HEAP@ ? __StackTop - @MAIN_STACK@ : __sf_heap_start;
    __sf_heap_size = __StackLimit - __sf_heap_start;
    ASSERT((__Vectors == ORIGIN(CODE)) && ((__Vectors & 1023) == 0), "misaligned vectors")
    ASSERT(__sf_heap_start + @MAIN_STACK@ <= __StackTop, "RAM overflow: static data leaves less than main_stack (@MAIN_STACK@ bytes) for the main stack")
    ASSERT(!@AUTO_HEAP@ || __sf_heap_start + 4096 <= __StackLimit, "RAM overflow: less than 4096 bytes remain for the automatic heap. Reduce static data or main_stack (@MAIN_STACK@ bytes), or set memory.heap.enabled to false")

    /* Discard destructors that never run and non-loadable compiler and
     * build-host strings. */
    /DISCARD/ : { *(.fini_array .fini_array.*) *(.comment) }
}
