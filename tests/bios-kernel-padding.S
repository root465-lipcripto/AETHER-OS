/* Test-only padding crosses the old BIOS slot and several 64 KiB segments. */
.section .text.test_padding,"ax",@progbits
.space PADDING_BYTES, 0x90
