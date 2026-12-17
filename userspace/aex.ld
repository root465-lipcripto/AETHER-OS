OUTPUT_FORMAT(elf64-x86-64)
OUTPUT_ARCH(i386:x86-64)
ENTRY(_start)
SECTIONS
{
    . = 0x0000000100010000;
    .text : ALIGN(16) {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
    }
    . = 0x0000000100050000;
    .data : ALIGN(16) {
        *(.data .data.*)
    }
    . = ALIGN(64);
    .tdata : ALIGN(16) {
        __aether_tls_start = .;
        *(.tdata .tdata.*)
        __aether_tls_data_end = .;
    }
    .tbss (NOLOAD) : ALIGN(16) {
        *(.tbss .tbss.*) *(.tcommon)
        __aether_tls_end = .;
    }
    __aether_tls_align = MAX(16, MAX(ALIGNOF(.tdata), ALIGNOF(.tbss)));
    ASSERT(__aether_tls_align <= 64, "AEX TLS alignment exceeds 64 bytes")
    . = MAX(., __aether_tls_end);
    .bss (NOLOAD) : ALIGN(16) {
        __aex_bss_start = .;
        *(.bss .bss.*)
        *(.lbss .lbss.*)
        *(COMMON)
        __aex_bss_end = .;
    }
    /DISCARD/ : { *(.eh_frame .eh_frame.*) *(.comment) *(.note .note.*) }
}
