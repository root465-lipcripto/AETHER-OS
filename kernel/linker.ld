ENTRY(_start)
PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}
SECTIONS
{
    . = 0x100000;
    __kernel_text_start = .;
    .text.entry : ALIGN(16) { *(.text.entry) } :text
    .text : ALIGN(16) { *(.text .text.*) } :text
    __kernel_text_end = ALIGN(., 4096);
    . = __kernel_text_end;
    __kernel_rodata_start = .;
    .aether.header : ALIGN(16) { KEEP(*(.aether.header)) } :text
    .rodata : ALIGN(16) { *(.rodata .rodata.*) *(.user_test) *(.user_task) } :text
    __kernel_rodata_end = ALIGN(., 4096);
    . = __kernel_rodata_end;
    __kernel_data_start = .;
    .data : ALIGN(16) { *(.data .data.*) } :data
    __kernel_file_end = .;
    .bss : ALIGN(16) {
        __bss_start = .;
        *(COMMON) *(.bss .bss.*)
        . = ALIGN(16);
        __bss_end = .;
    } :data
    __kernel_data_end = ALIGN(., 4096);
    . = __kernel_data_end;
    kernel_end = .;
    /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) }
}
