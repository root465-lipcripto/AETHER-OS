/* Test-only code padding puts the image header beyond the first 64 KiB. */
.section .text.test_padding,"ax",@progbits
.space 16384, 0x90
