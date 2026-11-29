.section .rodata
.align 16
.globl g_menuElfStart
.globl g_menuElfEnd
g_menuElfStart:
    .incbin "build/vice_suite.elf"
g_menuElfEnd:
