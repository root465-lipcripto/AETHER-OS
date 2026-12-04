.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $0, %rax
    int $0x80
    cmpq $1, %rax
    jne .Lexit_fail

    movabsq $0x0000000100050000 + (welcome - data_start), %rdi
    movq $(welcome_end - welcome), %rsi
    call .Lwrite

.Lprompt:
    movabsq $0x0000000100050000 + (prompt - data_start), %rdi
    movq $(prompt_end - prompt), %rsi
    call .Lwrite
    movq $9, %rax
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movq $128, %rsi
    int $0x80
    cmpq $0, %rax
    jl .Lunknown
    movq %rax, %r14

    movq $4, %rdx
    movabsq $0x0000000100050000 + (cmd_help - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lhelp
    movq $7, %rdx
    movabsq $0x0000000100050000 + (cmd_version - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lversion
    movq $2, %rdx
    movabsq $0x0000000100050000 + (cmd_ls - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Llist
    movq $4, %rdx
    movabsq $0x0000000100050000 + (cmd_exit - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lexit
    cmpq $0, %r14
    je .Lprompt
.Lunknown:
    movabsq $0x0000000100050000 + (unknown_msg - data_start), %rdi
    movq $(unknown_end - unknown_msg), %rsi
    call .Lwrite
    jmp .Lprompt
.Lhelp:
    movabsq $0x0000000100050000 + (help_msg - data_start), %rdi
    movq $(help_end - help_msg), %rsi
    call .Lwrite
    jmp .Lprompt
.Lversion:
    movabsq $0x0000000100050000 + (version_msg - data_start), %rdi
    movq $(version_end - version_msg), %rsi
    call .Lwrite
    jmp .Lprompt
.Llist:
    movq $10, %rax
    movabsq $0x0000000100050000 + (list_buffer - data_start), %rdi
    movq $4096, %rsi
    int $0x80
    testq %rax, %rax
    js .Lunknown
    movq %rax, %r12
    movabsq $0x0000000100050000 + (list_buffer - data_start), %r13
.Llist_write:
    testq %r12, %r12
    jz .Lprompt
    movq %r12, %rsi
    cmpq $256, %rsi
    jbe .Llist_chunk
    movq $256, %rsi
.Llist_chunk:
    movq $1, %rax
    movq %r13, %rdi
    int $0x80
    testq %rax, %rax
    jle .Lunknown
    addq %rax, %r13
    subq %rax, %r12
    jmp .Llist_write
.Lexit:
    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lexit_fail:
    movq $285, %rdi
    movq $5, %rax
    int $0x80
    ud2

.Lwrite:
    movq $1, %rax
    int $0x80
    ret
.Lmatches:
    cmpq %r14, %rdx
    jne .Lno_match
.Lcompare:
    movabsq $0x0000000100050100, %rdi
    movq %rdx, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lno_match:
    xorq %rax, %rax
    ret

.section .data,"aw",@progbits
data_start:
welcome:
.ascii "AETHER INIT AEX USER MODE OK\n"
welcome_end:
prompt:
.ascii "aether> "
prompt_end:
help_msg:
.ascii "help version ls exit\n"
help_end:
version_msg:
.ascii "AETHER ABI v1\n"
version_end:
unknown_msg:
.ascii "unknown command\n"
unknown_end:
cmd_help:
.ascii "help"
cmd_help_end:
cmd_version:
.ascii "version"
cmd_version_end:
cmd_ls:
.ascii "ls"
cmd_ls_end:
cmd_exit:
.ascii "exit"
cmd_exit_end:
.space (0x100 - (. - data_start))
line_buffer:
.space 128
list_buffer:
.space 4096
