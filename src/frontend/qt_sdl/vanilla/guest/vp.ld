/* One feature's block. build.py sets VP_BASE and VP_SIZE. */
ENTRY(vpHeader)
SECTIONS
{
    . = VP_BASE;
    .code : {
        KEEP(*(.vpheader))
        KEEP(*(.vpexports))
        *(.text .text.* .rodata .rodata.* .glue_7 .glue_7t .v4_bx .vfp11_veneer)
        . = ALIGN(4);
        vp_hooks = .;
        KEEP(*(.vphooks))
        vp_hooks_end = .;
        vp_code_end = .;
    }
    .bss (NOLOAD) : {
        KEEP(*(.vpshared))
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
        vp_ram_end = .;
    }
    ASSERT(vp_ram_end <= VP_BASE + VP_SIZE, "too big for the feature's block")
    /* A restart of the game doesn't reload our code, so changed starting values would stay changed. */
    .data : { *(.data .data.*) }
    ASSERT(SIZEOF(.data) == 0, "use zeroed or const data: .data is not allowed")
    /DISCARD/ : { *(.ARM.*) *(.comment) *(.note*) *(.eh_frame*) }
}
