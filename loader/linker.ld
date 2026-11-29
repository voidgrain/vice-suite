PHDRS {
    text PT_LOAD FLAGS(5);   /* PF_R | PF_X */
    ro   PT_LOAD FLAGS(4);   /* PF_R */
    data PT_LOAD FLAGS(6);   /* PF_R | PF_W */
    dyn  PT_DYNAMIC FLAGS(6);
}

SECTIONS {
    . = 0x0;
    .text : { *(.text.entry) *(.text .text.*) } :text

    . = ALIGN(0x4000);
    .rodata : { *(.rodata .rodata.*) } :ro
    .dynsym : { *(.dynsym) } :ro
    .dynstr : { *(.dynstr) } :ro
    .hash : { *(.hash) } :ro
    .gnu.hash : { *(.gnu.hash) } :ro
    .rela.dyn : { *(.rela.*) } :ro

    . = ALIGN(0x4000);
    .dynamic : { *(.dynamic) } :data :dyn
    .got : { *(.got .got.plt) } :data
    .data : { *(.data .data.*) } :data
    .bss : { *(.bss .bss.* COMMON) } :data
}
