SECTIONS
{
    . = 0x6000;
    .text : { *(.text) }
    /DISCARD/ : { *(.note*) *(.comment) *(.data*) *(.bss*) }
}
