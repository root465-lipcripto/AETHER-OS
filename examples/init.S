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
    call .Lload_services

.Lprompt:
    movabsq $0x0000000100050000 + (prompt - data_start), %rdi
    movq $(prompt_end - prompt), %rsi
    call .Lwrite
.Lread_shell:
    movq $32, %rax
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movq $128, %rsi
    int $0x80
    cmpq $-11, %rax
    je .Ldesktop_receive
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
    movq $6, %rdx
    movabsq $0x0000000100050000 + (cmd_reboot - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lreboot
    movq $8, %rdx
    movabsq $0x0000000100050000 + (cmd_poweroff - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lpoweroff
    movq $10, %rdx
    movabsq $0x0000000100050000 + (cmd_svc_status - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lsvc_status
    movq $12, %rdx
    movabsq $0x0000000100050000 + (cmd_svc_shutdown - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lsvc_shutdown
    movq $8, %rdx
    movabsq $0x0000000100050000 + (cmd_svc_boot - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lsvc_boot
    call .Lsvc_parse
    testq %rax, %rax
    jnz .Lsvc_send
    movq $6, %rdx
    movabsq $0x0000000100050000 + (cmd_browse - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jz .Lcheck_settings
    movl $6, %r12d
    jmp .Lstart
.Lcheck_settings:
    movq $8, %rdx
    movabsq $0x0000000100050000 + (terminal_name - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jz .Lcheck_settings_name
    movl $9, %r12d
    jmp .Lstart
.Lcheck_settings_name:
    movq $5, %rdx
    movabsq $0x0000000100050000 + (games_name - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jz .Lcheck_settings_command
    movl $10, %r12d
    jmp .Lstart
.Lcheck_settings_command:
    movq $8, %rdx
    movabsq $0x0000000100050000 + (cmd_settings - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jz .Lcheck_ls
    movl $4, %r12d
    jmp .Lstart
.Lcheck_ls:
    movq $2, %rdx
    movabsq $0x0000000100050000 + (cmd_ls - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Llist
    cmpq $4, %r14
    jb .Lcheck_rm
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    cmpw $0x736c, (%rdi) /* ls */
    jne .Lcheck_mkdir
    cmpb $32, 2(%rdi)
    je .Llist_path
.Lcheck_mkdir:
    cmpq $7, %r14
    jb .Lcheck_rm
    cmpl $0x69646b6d, (%rdi) /* mkdi */
    jne .Lcheck_rm
    cmpw $0x2072, 4(%rdi) /* r */
    je .Lmkdir
.Lcheck_rm:
    cmpq $4, %r14
    jb .Lcheck_rename
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    cmpw $0x6d72, (%rdi) /* rm */
    jne .Lcheck_rename
    cmpb $32, 2(%rdi)
    je .Ldelete
.Lcheck_rename:
    cmpq $8, %r14
    jb .Lcheck_exit
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movabsq $0x0000000100050000 + (cmd_rename_prefix - data_start), %rsi
    movq $7, %rcx
    repe cmpsb
    je .Lrename
.Lcheck_exit:
    movq $4, %rdx
    movabsq $0x0000000100050000 + (cmd_exit - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lexit
    movq $12, %rdx
    movabsq $0x0000000100050000 + (cmd_stage_update - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jz .Lcheck_other_commands
    movl $8, %r12d
    jmp .Lstart
.Lcheck_other_commands:
    movabsq $0x0000000100050000 + (cmd_cat_prefix - data_start), %rsi
    call .Lstarts_with_cat
    testq %rax, %rax
    jnz .Lcat
    movabsq $0x0000000100050000 + (cmd_run_prefix - data_start), %rsi
    call .Lstarts_with_run
    testq %rax, %rax
    jnz .Lrun
    movabsq $0x0000000100050000 + (cmd_start_prefix - data_start), %rsi
    call .Lstarts_with_start
    testq %rax, %rax
    jz .Lcheck_start_read
    xorl %r12d, %r12d
    jmp .Lstart
.Lcheck_start_read:
    movabsq $0x0000000100050000 + (cmd_start_read_prefix - data_start), %rsi
    call .Lstarts_with_start_read
    testq %rax, %rax
    jz .Lcheck_start_net
    movl $1, %r12d
    jmp .Lstart
.Lcheck_start_net:
    movabsq $0x0000000100050000 + (cmd_start_net_prefix - data_start), %rsi
    call .Lstarts_with_start_net
    testq %rax, %rax
    jnz .Lstart_net
    movabsq $0x0000000100050000 + (cmd_edit_prefix - data_start), %rsi
    call .Lstarts_with_edit
    testq %rax, %rax
    jz .Lcheck_wait
    movl $3, %r12d
    jmp .Lstart
.Lcheck_wait:
    movq $4, %rdx
    movabsq $0x0000000100050000 + (cmd_wait - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lwait
    call .Lstarts_with_wait
    testq %rax, %rax
    jnz .Lwait_selected_setup
    call .Lstarts_with_stop
    testq %rax, %rax
    jnz .Lstop_selected_setup
    movq $6, %rdx
    movabsq $0x0000000100050000 + (cmd_status - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lstatus
    movq $4, %rdx
    movabsq $0x0000000100050000 + (cmd_reap - data_start), %rsi
    call .Lmatches
    testq %rax, %rax
    jnz .Lreap
    cmpq $0, %r14
    je .Lprompt
.Lunknown:
    movabsq $0x0000000100050000 + (unknown_msg - data_start), %rdi
    movq $(unknown_end - unknown_msg), %rsi
    call .Lwrite
    jmp .Lprompt

/* The shell accepts two space-free paths. The kernel validates both. */
.Lrename:
    movl $7, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lrename_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %r9
    cmpl $1, (%r9)
    jne .Lrename_failed
    movl 4(%r9), %r10d
    movabsq $0x0000000100050000 + (rename_destination - data_start), %r9
.Lrename_call:
    testq %r10, %r10
    jz .Lrename_failed
    movq $52, %rax
    movq %r9, %rdx
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    movabsq $0x0000000100050000 + (run_args - data_start), %r10
    movl 4(%r10), %r10d
    int $0x80
    testq %rax, %rax
    js .Lrename_failed
    movabsq $0x0000000100050000 + (rename_ok - data_start), %rdi
    movq $(rename_ok_end - rename_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lrename_failed:
    movabsq $0x0000000100050000 + (rename_error - data_start), %rdi
    movq $(rename_error_end - rename_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Ldelete:
    movl $3, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Ldelete_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Ldelete_failed
    movq $53, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    int $0x80
    testq %rax, %rax
    js .Ldelete_failed
    movabsq $0x0000000100050000 + (delete_ok - data_start), %rdi
    movq $(delete_ok_end - delete_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Ldelete_failed:
    movabsq $0x0000000100050000 + (delete_error - data_start), %rdi
    movq $(delete_error_end - delete_error), %rsi
    call .Lwrite
    jmp .Lprompt

.Lmkdir:
    movl $6, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lmkdir_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lmkdir_failed
    movq $50, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    int $0x80
    testq %rax, %rax
    js .Lmkdir_failed
    movabsq $0x0000000100050000 + (mkdir_ok - data_start), %rdi
    movq $(mkdir_ok_end - mkdir_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lmkdir_failed:
    movabsq $0x0000000100050000 + (mkdir_error - data_start), %rdi
    movq $(mkdir_error_end - mkdir_error), %rsi
    call .Lwrite
    jmp .Lprompt

/* A desktop request is handled only between console lines. The compositor
   cannot choose an executable or a file capability. */
.Ldesktop_receive:
    movq $23, %rax
    movabsq $0x0000000100050000 + (desktop_message - data_start), %rdi
    movq $64, %rsi
    movabsq $0x0000000100050000 + (desktop_sender - data_start), %rdx
    int $0x80
    cmpq $16, %rax
    jne .Lread_shell
    movabsq $0x0000000100050000 + (desktop_sender - data_start), %rdi
    movq (%rdi), %rax
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq (%rdi), %rax
    jne .Lread_shell
    movabsq $0x0000000100050000 + (desktop_message - data_start), %rdi
    cmpl $0x41535431, (%rdi)
    jne .Lread_shell
    cmpl $3, 4(%rdi)
    jne .Lread_shell
    movq 8(%rdi), %rax
    cmpq $5, %rax
    ja .Lread_shell
    incl %eax
    movabsq $0x0000000100050000 + (desktop_pending - data_start), %rdi
    movl %eax, (%rdi)
    movabsq $0x0000000100050000 + (desktop_newline - data_start), %rdi
    movq $1, %rsi
    call .Lwrite
    jmp .Lreap

.Ldesktop_launch:
    movabsq $0x0000000100050000 + (desktop_pending - data_start), %rdi
    movl (%rdi), %eax
    movl $0, (%rdi)
    cmpl $1, %eax
    je .Ldesktop_files
    cmpl $2, %eax
    je .Ldesktop_settings
    cmpl $4, %eax
    je .Ldesktop_web
    cmpl $5, %eax
    je .Ldesktop_terminal
    cmpl $6, %eax
    je .Ldesktop_games
    movabsq $0x0000000100050000 + (desktop_edit_command - data_start), %rsi
    movq $(desktop_edit_end - desktop_edit_command), %rcx
    movl $3, %r12d
    jmp .Ldesktop_command
.Ldesktop_games:
    movabsq $0x0000000100050000 + (games_name - data_start), %rsi
    movq $5, %rcx
    movl $10, %r12d
    jmp .Ldesktop_command
.Ldesktop_terminal:
    movabsq $0x0000000100050000 + (terminal_name - data_start), %rsi
    movq $8, %rcx
    movl $9, %r12d
    jmp .Ldesktop_command
.Ldesktop_web:
    movabsq $0x0000000100050000 + (cmd_browse - data_start), %rsi
    movq $6, %rcx
    movl $6, %r12d
    jmp .Ldesktop_command
.Ldesktop_files:
    movabsq $0x0000000100050000 + (desktop_files_command - data_start), %rsi
    movq $(desktop_files_end - desktop_files_command), %rcx
    movl $7, %r12d
    jmp .Ldesktop_command
.Ldesktop_settings:
    movabsq $0x0000000100050000 + (cmd_settings - data_start), %rsi
    movq $8, %rcx
    movl $4, %r12d
.Ldesktop_command:
    movq %rcx, %r14
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    rep movsb
    jmp .Lstart
.Lsvc_status:
    movl $1, %eax
    jmp .Lsvc_send
.Lsvc_shutdown:
    movl $5, %eax
    jmp .Lsvc_send
.Lsvc_boot:
    movl $5, %r12d
    jmp .Lstart
/* Return an operation in EAX and the name offset in R13, or zero. */
.Lsvc_parse:
    cmpq $5, %r14
    jb .Lsvc_no_match
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    cmpl $0x20637673, (%rdi) /* svc */
    jne .Lsvc_no_match
    movabsq $0x0000000100050000 + (cmd_svc_stop - data_start), %rsi
    movq $9, %rcx
    cmpq %rcx, %r14
    jbe .Lsvc_no_match
    repe cmpsb
    je .Lsvc_is_stop
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movabsq $0x0000000100050000 + (cmd_svc_start - data_start), %rsi
    movq $10, %rcx
    cmpq %rcx, %r14
    jbe .Lsvc_no_match
    repe cmpsb
    je .Lsvc_is_start
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movabsq $0x0000000100050000 + (cmd_svc_restart - data_start), %rsi
    movq $12, %rcx
    cmpq %rcx, %r14
    jbe .Lsvc_no_match
    repe cmpsb
    jne .Lsvc_no_match
    movl $4, %eax
    movl $12, %r13d
    ret
.Lsvc_is_stop:
    movl $2, %eax
    movl $9, %r13d
    ret
.Lsvc_is_start:
    movl $3, %eax
    movl $10, %r13d
    ret
.Lsvc_no_match:
    xorl %eax, %eax
    ret
.Lsvc_send:
    movl %eax, %r12d
    movabsq $0x0000000100050000 + (svc_message - data_start), %rdi
    movl $0x41535631, (%rdi)
    movl %r12d, 4(%rdi)
    addq $8, %rdi
    xorq %rax, %rax
    movq $7, %rcx
    rep stosq
    cmpl $1, %r12d
    je .Lsvc_transmit
    cmpl $5, %r12d
    je .Lsvc_transmit
    /* Parse one service name with the same quote/escape rules as AFS paths. */
    movl %r13d, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lsvc_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %r10
    cmpl $0, (%r10)
    jne .Lsvc_failed
    movabsq $0x0000000100050000 + (run_name_length - data_start), %r10
    movl (%r10), %ecx
    cmpq $56, %rcx
    ja .Lsvc_failed
    movabsq $0x0000000100050000 + (run_name - data_start), %rsi
    movabsq $0x0000000100050000 + (svc_message - data_start), %rdi
    addq $8, %rdi
    rep movsb
.Lsvc_transmit:
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rdi
    movq (%rdi), %rdi
    testq %rdi, %rdi
    jz .Lsvc_failed
    movq $3, %rax
    movabsq $0x0000000100050000 + (svc_message - data_start), %rsi
    movq $64, %rdx
    int $0x80
    cmpq $-11, %rax
    jne .Lsvc_sent
    movq $2, %rax
    int $0x80
    jmp .Lsvc_transmit
.Lsvc_sent:
    cmpq $64, %rax
    jne .Lsvc_failed
    movabsq $0x0000000100050000 + (svc_ok - data_start), %rdi
    movq $(svc_ok_end - svc_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lsvc_failed:
    movabsq $0x0000000100050000 + (svc_error - data_start), %rdi
    movq $(svc_error_end - svc_error), %rsi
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
.Lreboot:
    movq $65, %rax
    int $0x80
    movabsq $0x0000000100050000 + (reboot_error - data_start), %rdi
    movq $(reboot_error_end - reboot_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lpoweroff:
    movq $66, %rax
    int $0x80
    movabsq $0x0000000100050000 + (poweroff_error - data_start), %rdi
    movq $(poweroff_error_end - poweroff_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Llist:
    movabsq $0x0000000100050000 + (root_path - data_start), %rdi
    movq $1, %rsi
    jmp .Llist_call
.Llist_path:
    movl $3, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lunknown
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lunknown
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
.Llist_call:
    movq $49, %rax
    movabsq $0x0000000100050000 + (list_buffer - data_start), %rdx
    movq $4096, %r10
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
.Lcat:
    movl $4, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lcat_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lcat_failed
    movq $0, %r12
.Lcat_read:
    movq $48, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    movq %r12, %rdx
    movabsq $0x0000000100000000 + 0x50000 + (cat_buffer - data_start), %r10
    movq $256, %r8
    int $0x80
    testq %rax, %rax
    js .Lcat_failed
    testq %rax, %rax
    jz .Lprompt
    movq %rax, %r13
    movq $1, %rax
    movabsq $0x0000000100000000 + 0x50000 + (cat_buffer - data_start), %rdi
    movq %r13, %rsi
    int $0x80
    cmpq %r13, %rax
    jne .Lcat_failed
    addq %r13, %r12
    jmp .Lcat_read
.Lcat_failed:
    movabsq $0x0000000100050000 + (cat_error - data_start), %rdi
    movq $(cat_error_end - cat_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lrun:
    call .Lparse_run
    testq %rax, %rax
    jz .Lrun_failed
    movq $33, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    xorq %rdx, %rdx
    xorq %r8, %r8
    movabsq $0x0000000100050000 + (run_args - data_start), %r9
    xorq %r10, %r10
    int $0x80
    testq %rax, %rax
    js .Lrun_failed
    movq %rax, %r15
    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    testq %rax, %rax
    js .Lrun_failed
    testq %rax, %rax
    jne .Lrun_failed
    movabsq $0x0000000100050000 + (run_ok - data_start), %rdi
    movq $(run_ok_end - run_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lrun_failed:
    movabsq $0x0000000100050000 + (run_error - data_start), %rdi
    movq $(run_error_end - run_error), %rsi
    call .Lwrite
    jmp .Lprompt

/* Parse run NAME [ARGS...] with single/double quotes and backslash escapes. */
.Lparse_run:
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    movl $0, (%rsi)
    movl $4, %r15d
    jmp .Lparse_aex_command
.Lparse_start:
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    movl $0, (%rsi)
    movl $6, %r15d
    cmpl $1, %r12d
    jne .Lparse_start_net
    movl $11, %r15d
    jmp .Lparse_aex_command
.Lparse_start_net:
    cmpl $2, %r12d
    jne .Lparse_aex_command
    movl $10, %r15d
    jmp .Lparse_aex_command
.Lparse_path_args:
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    movl $1, (%rsi)
.Lparse_aex_command:
    cld
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    xorl %eax, %eax
    movq $65, %rcx
    rep stosq
    movabsq $0x0000000100050000 + (line_buffer - data_start), %r8
    addq %r15, %r8
    movabsq $0x0000000100050000 + (line_buffer - data_start), %r9
    addq %r14, %r9
    xorl %r10d, %r10d /* quote character */
    xorl %r11d, %r11d /* word number; word zero is the AEX name */
    xorl %r13d, %r13d /* token active */
    xorl %ecx, %ecx   /* token length */
    movabsq $0x0000000100050000 + (run_name - data_start), %rdx
.Lrun_parse_loop:
    cmpq %r9, %r8
    jae .Lrun_parse_end
    movzbl (%r8), %eax
    incq %r8
    testl %r10d, %r10d
    jz .Lrun_parse_unquoted
    cmpb %r10b, %al
    je .Lrun_parse_quote_end
    cmpb $92, %al
    je .Lrun_parse_escape
    jmp .Lrun_parse_append
.Lrun_parse_unquoted:
    cmpb $32, %al
    je .Lrun_parse_space
    cmpb $9, %al
    je .Lrun_parse_space
    cmpb $39, %al
    je .Lrun_parse_single_quote
    cmpb $34, %al
    je .Lrun_parse_double_quote
    cmpb $92, %al
    je .Lrun_parse_escape
    jmp .Lrun_parse_append
.Lrun_parse_single_quote:
    movl $39, %r10d
    call .Lrun_begin_token
    testq %rax, %rax
    jz .Lrun_parse_bad
    jmp .Lrun_parse_loop
.Lrun_parse_double_quote:
    movl $34, %r10d
    call .Lrun_begin_token
    testq %rax, %rax
    jz .Lrun_parse_bad
    jmp .Lrun_parse_loop
.Lrun_parse_quote_end:
    xorl %r10d, %r10d
    jmp .Lrun_parse_loop
.Lrun_parse_space:
    testl %r13d, %r13d
    jz .Lrun_parse_loop
    call .Lrun_finish_token
    testq %rax, %rax
    jz .Lrun_parse_bad
    jmp .Lrun_parse_loop
.Lrun_parse_escape:
    cmpq %r9, %r8
    jae .Lrun_parse_bad
    movzbl (%r8), %eax
    incq %r8
.Lrun_parse_append:
    movabsq $0x0000000100050000 + (run_parse_char - data_start), %rsi
    movb %al, (%rsi)
    call .Lrun_begin_token
    testq %rax, %rax
    jz .Lrun_parse_bad
    movq $56, %rax
    testl %r11d, %r11d
    jz .Lrun_parse_check_size
    movq $63, %rax
.Lrun_parse_check_size:
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    cmpl $0, (%rsi)
    je .Lrun_parse_check_token_size
    cmpl $1, %r11d
    ja .Lrun_parse_check_token_size
    movq $96, %rax
.Lrun_parse_check_token_size:
    cmpq %rax, %rcx
    jae .Lrun_parse_bad
    movabsq $0x0000000100050000 + (run_parse_char - data_start), %rsi
    movb (%rsi), %al
    movb %al, (%rdx,%rcx)
    incq %rcx
    jmp .Lrun_parse_loop
.Lrun_parse_end:
    testl %r10d, %r10d
    jnz .Lrun_parse_bad
    testl %r13d, %r13d
    jz .Lrun_parse_check_words
    call .Lrun_finish_token
    testq %rax, %rax
    jz .Lrun_parse_bad
.Lrun_parse_check_words:
    testl %r11d, %r11d
    jnz .Lrun_parse_good
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    cmpl $0, (%rsi)
    je .Lrun_parse_bad
.Lrun_parse_good:
    movq $1, %rax
    ret
.Lrun_parse_bad:
    xorq %rax, %rax
    ret

/* Start the current token and select its bounded output slot. */
.Lrun_begin_token:
    testl %r13d, %r13d
    jnz .Lrun_begin_done
    cmpl $8, %r11d
    ja .Lrun_begin_invalid
    testl %r11d, %r11d
    jnz .Lrun_begin_argument
    movabsq $0x0000000100050000 + (run_name - data_start), %rdx
    jmp .Lrun_begin_active
.Lrun_begin_argument:
    movabsq $0x0000000100050000 + (run_args - data_start), %rdx
    movl %r11d, (%rdx)
    cmpl $1, %r11d
    jne .Lrun_begin_standard_argument
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    cmpl $1, (%rsi)
    jne .Lrun_begin_standard_argument
    movabsq $0x0000000100050000 + (rename_destination - data_start), %rdx
    jmp .Lrun_begin_active
.Lrun_begin_standard_argument:
    leaq -1(%r11), %rax
    shlq $6, %rax
    addq $8, %rdx
    addq %rax, %rdx
.Lrun_begin_active:
    xorl %ecx, %ecx
    movl $1, %r13d
.Lrun_begin_done:
    movq $1, %rax
    ret
.Lrun_begin_invalid:
    xorq %rax, %rax
    ret

/* Terminate a token, rejecting an empty executable name. */
.Lrun_finish_token:
    testl %r11d, %r11d
    jnz .Lrun_finish_store
    testq %rcx, %rcx
    jz .Lrun_begin_invalid
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rax
    movl %ecx, (%rax)
.Lrun_finish_store:
    cmpl $1, %r11d
    jne .Lrun_finish_write_nul
    movabsq $0x0000000100050000 + (parse_allow_single - data_start), %rsi
    cmpl $1, (%rsi)
    jne .Lrun_finish_write_nul
    movabsq $0x0000000100050000 + (run_args - data_start), %rsi
    movl %ecx, 4(%rsi)
.Lrun_finish_write_nul:
    movb $0, (%rdx,%rcx)
    incl %r11d
    xorl %r13d, %r13d
    xorl %ecx, %ecx
    movq $1, %rax
    ret

.Lstart_read:
    movl $1, %r12d
    jmp .Lstart
.Lstart_net:
    movl $2, %r12d
    jmp .Lstart
.Lstart:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    cmpl $4, %ecx
    jae .Lstart_failed
    cmpl $3, %r12d
    je .Lstart_editor
    cmpl $4, %r12d
    je .Lstart_settings
    cmpl $5, %r12d
    je .Lstart_supervisor
    cmpl $6, %r12d
    je .Lstart_browser
    cmpl $7, %r12d
    je .Lstart_files
    cmpl $8, %r12d
    je .Lstart_update_stage
    cmpl $9, %r12d
    je .Lstart_terminal
    cmpl $10, %r12d
    je .Lstart_games
    call .Lparse_start
    testq %rax, %rax
    jz .Lstart_failed
    testl %r12d, %r12d
    jz .Lstart_without_rights
    cmpl $2, %r12d
    jne .Lstart_net_without_key_cap
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rdi
    cmpl $16, (%rdi)
    jne .Lstart_net_check_neighbor
    movabsq $0x0000000100050000 + (run_name - data_start), %rsi
    movabsq $0x0000000100050000 + (ipv6_control_name - data_start), %rdi
    movq $16, %rcx
    repe cmpsb
    je .Lstart_net_with_key_cap
.Lstart_net_check_neighbor:
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rdi
    cmpl $8, (%rdi)
    jne .Lstart_net_without_key_cap
    movabsq $0x0000000100050000 + (run_name - data_start), %rsi
    movabsq $0x0000000100050000 + (neighbor_name - data_start), %rdi
    movq $8, %rcx
    repe cmpsb
    jne .Lstart_net_without_key_cap
.Lstart_net_with_key_cap:
    movq $62, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    movq $8, %rdx
    movabsq $0x0000000100050000 + (network_iid_cap - data_start), %r10
    movq $1, %r8
    movabsq $0x0000000100050000 + (run_args - data_start), %r9
    int $0x80
    jmp .Lstart_created
.Lstart_net_without_key_cap:
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    cmpl $2, %r12d
    jne .Lstart_read_rights
    movq $8, %rdx
    jmp .Lstart_create_rights
.Lstart_read_rights:
    movq $1, %rdx
.Lstart_create_rights:
    movq $33, %rax
    xorq %r8, %r8
    movabsq $0x0000000100050000 + (run_args - data_start), %r9
    xorq %r10, %r10
    int $0x80
    jmp .Lstart_created
.Lstart_games:
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    je .Lstart_failed
    movq $13, %rax
    movabsq $0x0000000100050000 + (games_name - data_start), %rdi
    movq $5, %rsi
    xorq %rdx, %rdx
    int $0x80
    jmp .Lstart_created
.Lstart_terminal:
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    je .Lstart_failed
    movq $13, %rax
    movabsq $0x0000000100050000 + (terminal_name - data_start), %rdi
    movq $8, %rsi
    movq $247, %rdx
    int $0x80
    jmp .Lstart_created
.Lstart_settings:
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    je .Lstart_failed
    movq $14, %rax
    movabsq $0x0000000100050000 + (settings_name - data_start), %rdi
    movq $8, %rsi
    movq $64, %rdx
    movabsq $0x0000000100050000 + (settings_cap - data_start), %r10
    movq $1, %r8
    int $0x80
    jmp .Lstart_created
.Lstart_browser:
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    je .Lstart_failed
    /* Read local documents and delegate network access only to the named image. */
    movq $14, %rax
    movabsq $0x0000000100050000 + (browser_name - data_start), %rdi
    movq $7, %rsi
    movq $9, %rdx
    movabsq $0x0000000100050000 + (browser_cap - data_start), %r10
    movq $1, %r8
    int $0x80
    jmp .Lstart_created
.Lstart_files:
    /* Files can rename and delete entries, but cannot write file contents. */
    movq $13, %rax
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    addq $11, %rdi
    movq %r14, %rsi
    subq $11, %rsi
    movq $49, %rdx
    int $0x80
    jmp .Lstart_created
.Lstart_update_stage:
    /* Explicit staging grants access only to the input and candidate files. */
    movq $14, %rax
    movabsq $0x0000000100050000 + (update_stage_name - data_start), %rdi
    movq $12, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050000 + (update_stage_caps - data_start), %r10
    movq $8, %r8
    int $0x80
    jmp .Lstart_created
.Lstart_supervisor:
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    jne .Lstart_failed
    movq $14, %rax
    movabsq $0x0000000100050000 + (supervisor_name - data_start), %rdi
    movq $10, %rsi
    movq $13, %rdx
    movabsq $0x0000000100050000 + (supervisor_cap - data_start), %r10
    movq $2, %r8
    int $0x80
    jmp .Lstart_created
.Lstart_editor:
    /* Delegate read/write for exactly the requested path. */
    movl $5, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lstart_failed
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lstart_failed
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    je .Lstart_failed
    movq $54, %rax
    movabsq $0x0000000100050000 + (editor_name - data_start), %rdi
    movq $6, %rsi
    movabsq $0x0000000100050000 + (run_name - data_start), %rdx
    movabsq $0x0000000100050000 + (run_name_length - data_start), %r10
    movl (%r10), %r10d
    movq $3, %r8
    int $0x80
    jmp .Lstart_created
.Lstart_without_rights:
    movq $33, %rax
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rsi
    movl (%rsi), %esi
    xorq %rdx, %rdx
    xorq %r8, %r8
    movabsq $0x0000000100050000 + (run_args - data_start), %r9
    xorq %r10, %r10
    int $0x80
.Lstart_created:
    testq %rax, %rax
    jle .Lstart_failed
    movq %rax, %r15
    cmpl $8, %r12d
    je .Lstart_record_child
    cmpl $5, %r12d
    jne .Lstart_connect_compositor
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rdi
    movq %r15, (%rdi)
    jmp .Lstart_record_child
.Lstart_connect_compositor:
    /* When the optional compositor is running, bootstrap each interactive
       AEX with its handle and grant only the two IPC send directions. */
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq (%rdi), %rsi
    testq %rsi, %rsi
    jz .Lstart_record_child
    movq $25, %rax
    movq %rsi, %rdi
    movq %r15, %rsi
    int $0x80
    testq %rax, %rax
    jne .Lstart_compositor_failed
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq (%rdi), %rsi
    movq $25, %rax
    movq %r15, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lstart_compositor_failed
    cmpl $4, %r12d
    jne .Lstart_send_bootstrap
    movabsq $0x0000000100050000 + (control_settings - data_start), %rdi
    movq %r15, 8(%rdi)
.Lsettings_register:
    movq $3, %rax
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq (%rdi), %rdi
    movabsq $0x0000000100050000 + (control_settings - data_start), %rsi
    movq $16, %rdx
    int $0x80
    cmpq $-11, %rax
    jne .Lsettings_registered
    movq $2, %rax
    int $0x80
    jmp .Lsettings_register
.Lsettings_registered:
    cmpq $16, %rax
    jne .Lstart_compositor_failed
.Lstart_send_bootstrap:
    movq $3, %rax
    movq %r15, %rdi
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lstart_compositor_failed
    cmpl $3, %r12d
    jne .Lstart_record_child
    /* Send the byte length, followed by bounded path chunks. */
    movabsq $0x0000000100050000 + (editor_path_length - data_start), %rsi
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rax
    movl (%rax), %eax
    movq %rax, (%rsi)
    movq $36, %rax
    movq %r15, %rdi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lstart_compositor_failed
    xorq %r13, %r13
.Leditor_send_name:
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rdx
    movl (%rdx), %edx
    subq %r13, %rdx
    jz .Lstart_record_child
    cmpq $64, %rdx
    jbe .Leditor_chunk
    movq $64, %rdx
.Leditor_chunk:
    movabsq $0x0000000100050000 + (run_name - data_start), %rsi
    addq %r13, %rsi
    movq %r15, %rdi
    movq $36, %rax
    movq %rdx, %r12
    int $0x80
    cmpq %r12, %rax
    jne .Lstart_compositor_failed
    addq %r12, %r13
    jmp .Leditor_send_name
.Lstart_record_child:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq %r15, (%rdi,%rcx,8)
    incl %ecx
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl %ecx, (%rdi)
    movabsq $0x0000000100050000 + (start_ok - data_start), %rdi
    movq $(start_ok_end - start_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstart_compositor_failed:
    movq %r15, %rdi
    movq $15, %rax
    int $0x80
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq $0, (%rdi)
    jmp .Lstart_failed
.Lstart_failed:
    movabsq $0x0000000100050000 + (start_error - data_start), %rdi
    movq $(start_error_end - start_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lwait:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %r13d
    testl %r13d, %r13d
    jz .Lwait_empty
    xorl %r12d, %r12d
    xorl %r15d, %r15d
.Lwait_loop:
    cmpl %r13d, %r12d
    jae .Lwait_done
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r12,8), %rdi
    movq $11, %rax
    int $0x80
    testq %rax, %rax
    jz .Lwait_next
    movl $1, %r15d
.Lwait_next:
    call .Lforget_supervisor
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rsi
    cmpq (%rsi), %rdi
    jne .Lwait_next_advance
    movq $0, (%rsi)
.Lwait_next_advance:
    incl %r12d
    jmp .Lwait_loop
.Lwait_done:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl $0, (%rdi)
    testl %r15d, %r15d
    jnz .Lwait_failed
    movabsq $0x0000000100050000 + (wait_ok - data_start), %rdi
    movq $(wait_ok_end - wait_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lwait_empty:
    movabsq $0x0000000100050000 + (status_empty - data_start), %rdi
    movq $(status_empty_end - status_empty), %rsi
    call .Lwrite
    jmp .Lprompt
.Lwait_failed:
    movabsq $0x0000000100050000 + (wait_error - data_start), %rdi
    movq $(wait_error_end - wait_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lwait_selected_setup:
    movl %eax, %r15d
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    cmpl %ecx, %r15d
    ja .Lwait_failed
    testl %r15d, %r15d
    jz .Lwait_failed
    decl %r15d
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r15,8), %r13
    movq %r13, %rdi
    movq $12, %rax
    int $0x80
    cmpq $1, %rax
    jb .Lwait_failed
    cmpq $4, %rax
    ja .Lwait_failed
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r15,8), %rdi
    movq $11, %rax
    int $0x80
    testq %rax, %rax
    jnz .Lwait_selected_error_result
    xorl %r14d, %r14d
    jmp .Lwait_selected_remove
.Lwait_selected_error_result:
    movl $1, %r14d
.Lwait_selected_remove:
    movq %r13, %rdi
    call .Lforget_supervisor
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq (%rdi), %r13
    jne .Lwait_selected_remove_handles
    movq $0, (%rdi)
.Lwait_selected_remove_handles:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    movl %r15d, %edx
.Lwait_selected_shift:
    leal 1(%edx), %eax
    cmpl %ecx, %eax
    jae .Lwait_selected_shrink
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%rax,8), %rax
    movq %rax, (%rdi,%rdx,8)
    incl %edx
    jmp .Lwait_selected_shift
.Lwait_selected_shrink:
    decl %ecx
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl %ecx, (%rdi)
    testl %r14d, %r14d
    jnz .Lwait_failed
    movabsq $0x0000000100050000 + (wait_selected_ok - data_start), %rdi
    movq $(wait_selected_ok_end - wait_selected_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstop_selected_setup:
    movl %eax, %r15d
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    cmpl %ecx, %r15d
    ja .Lstop_failed
    testl %r15d, %r15d
    jz .Lstop_failed
    decl %r15d
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r15,8), %r13
    movq %r13, %rdi
    movq $15, %rax
    int $0x80
    testq %rax, %rax
    js .Lstop_failed
    cmpq $1, %rax
    ja .Lstop_failed
    movl %eax, %r14d
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r15,8), %rdi
    movq $11, %rax
    int $0x80
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    movl %r15d, %edx
.Lstop_selected_shift:
    leal 1(%edx), %eax
    cmpl %ecx, %eax
    jae .Lstop_selected_shrink
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%rax,8), %rax
    movq %rax, (%rdi,%rdx,8)
    incl %edx
    jmp .Lstop_selected_shift
.Lstop_selected_shrink:
    movq %r13, %rdi
    call .Lforget_supervisor
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    cmpq (%rdi), %r13
    jne .Lstop_selected_shrink_handles
    movq $0, (%rdi)
.Lstop_selected_shrink_handles:
    decl %ecx
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl %ecx, (%rdi)
    testl %r14d, %r14d
    jnz .Lstop_already_exited
    movabsq $0x0000000100050000 + (stop_ok - data_start), %rdi
    movq $(stop_ok_end - stop_ok), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstop_already_exited:
    movabsq $0x0000000100050000 + (stop_exited - data_start), %rdi
    movq $(stop_exited_end - stop_exited), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstop_failed:
    movabsq $0x0000000100050000 + (stop_error - data_start), %rdi
    movq $(stop_error_end - stop_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstatus:
    movabsq $0x0000000100050000 + (child_snapshot - data_start), %rdi
    movq $4, %rsi
    movq $63, %rax
    int $0x80
    testq %rax, %rax
    js .Lstatus_failed
    movl %eax, %r13d
    testl %r13d, %r13d
    jz .Lstatus_empty
    xorl %r12d, %r12d
.Lstatus_loop:
    cmpl %r13d, %r12d
    jae .Lprompt
    movabsq $0x0000000100050000 + (child_snapshot - data_start), %rdi
    movq %r12, %rax
    imulq $24, %rax
    addq %rax, %rdi
    movl 8(%rdi), %eax
    cmpq $1, %rax
    je .Lstatus_ready
    cmpq $2, %rax
    je .Lstatus_running
    cmpq $3, %rax
    je .Lstatus_blocked
    cmpq $4, %rax
    je .Lstatus_exited
    jmp .Lstatus_failed
.Lstatus_ready:
    movabsq $0x0000000100050000 + (status_ready - data_start), %rsi
    jmp .Lstatus_emit
.Lstatus_running:
    movabsq $0x0000000100050000 + (status_running - data_start), %rsi
    jmp .Lstatus_emit
.Lstatus_blocked:
    movabsq $0x0000000100050000 + (status_blocked - data_start), %rsi
    jmp .Lstatus_emit
.Lstatus_exited:
    movabsq $0x0000000100050000 + (status_exited - data_start), %rsi
.Lstatus_emit:
    movabsq $0x0000000100050000 + (status_line - data_start), %rdi
    leaq 9(%rdi), %rdi
    movq $7, %rcx
    rep movsb
    movabsq $0x0000000100050000 + (status_line - data_start), %rdi
    movl %r12d, %eax
    addl $49, %eax
    movb %al, 6(%rdi)
    movq $1, %rax
    movq $17, %rsi
    int $0x80
    incl %r12d
    jmp .Lstatus_loop
.Lstatus_empty:
    movabsq $0x0000000100050000 + (status_empty - data_start), %rdi
    movq $(status_empty_end - status_empty), %rsi
    call .Lwrite
    jmp .Lprompt
.Lstatus_failed:
    movabsq $0x0000000100050000 + (status_error - data_start), %rdi
    movq $(status_error_end - status_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lreap:
    xorl %r12d, %r12d
    xorl %r14d, %r14d
    xorl %r15d, %r15d
.Lreap_loop:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %r13d
    cmpl %r13d, %r12d
    jae .Lreap_done
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r12,8), %rdi
    movq $12, %rax
    int $0x80
    cmpq $4, %rax
    jne .Lreap_next
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%r12,8), %rdi
    movq $11, %rax
    int $0x80
    call .Lforget_supervisor
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rsi
    cmpq (%rsi), %rdi
    jne .Lreap_wait_done
    movq $0, (%rsi)
.Lreap_wait_done:
    testq %rax, %rax
    jz .Lreap_shift_setup
    movl $1, %r14d
.Lreap_shift_setup:
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    movl %r12d, %edx
.Lreap_shift:
    leal 1(%edx), %eax
    cmpl %ecx, %eax
    jae .Lreap_shrink
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq (%rdi,%rax,8), %rax
    movq %rax, (%rdi,%rdx,8)
    incl %edx
    jmp .Lreap_shift
.Lreap_shrink:
    decl %ecx
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl %ecx, (%rdi)
    incl %r15d
    jmp .Lreap_loop
.Lreap_next:
    cmpq $1, %rax
    jb .Lreap_status_error
    cmpq $4, %rax
    ja .Lreap_status_error
    incl %r12d
    jmp .Lreap_loop
.Lreap_status_error:
    movl $1, %r14d
    incl %r12d
    jmp .Lreap_loop
.Lreap_done:
    movabsq $0x0000000100050000 + (desktop_pending - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Ldesktop_launch
    testl %r14d, %r14d
    jnz .Lreap_failed
    testl %r15d, %r15d
    jz .Lreap_empty
    movabsq $0x0000000100050000 + (reap_done - data_start), %rdi
    movq $(reap_done_end - reap_done), %rsi
    call .Lwrite
    jmp .Lprompt
.Lreap_empty:
    movabsq $0x0000000100050000 + (reap_empty - data_start), %rdi
    movq $(reap_empty_end - reap_empty), %rsi
    call .Lwrite
    jmp .Lprompt
.Lreap_failed:
    movabsq $0x0000000100050000 + (reap_error - data_start), %rdi
    movq $(reap_error_end - reap_error), %rsi
    call .Lwrite
    jmp .Lprompt
.Lforget_supervisor:
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rsi
    cmpq (%rsi), %rdi
    jne .Lforget_done
    movq $0, (%rsi)
.Lforget_done:
    ret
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
.Lstarts_with_cat:
    cmpq $4, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $4, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_run:
    cmpq $4, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $4, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_start:
    cmpq $6, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $6, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_start_read:
    cmpq $11, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $11, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_start_net:
    cmpq $10, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $10, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_edit:
    cmpq $5, %r14
    jb .Lno_match
    movabsq $0x0000000100050100, %rdi
    movq $5, %rcx
    repe cmpsb
    jne .Lno_match
    movq $1, %rax
    ret
.Lstarts_with_wait:
    cmpq $5, %r14
    jbe .Lno_match
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movabsq $0x0000000100050000 + (cmd_wait_prefix - data_start), %rsi
    movq $5, %rcx
    repe cmpsb
    jne .Lno_match
    movl $5, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lno_match
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lno_match
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rdi
    cmpl $1, (%rdi)
    jne .Lno_match
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movzbl (%rdi), %eax
    subl $48, %eax
    cmpl $9, %eax
    ja .Lno_match
    ret
.Lstarts_with_stop:
    cmpq $5, %r14
    jbe .Lno_match
    movabsq $0x0000000100050000 + (line_buffer - data_start), %rdi
    movabsq $0x0000000100050000 + (cmd_stop_prefix - data_start), %rsi
    movq $5, %rcx
    repe cmpsb
    jne .Lno_match
    movl $5, %r15d
    call .Lparse_path_args
    testq %rax, %rax
    jz .Lno_match
    movabsq $0x0000000100050000 + (run_args - data_start), %rdi
    cmpl $0, (%rdi)
    jne .Lno_match
    movabsq $0x0000000100050000 + (run_name_length - data_start), %rdi
    cmpl $1, (%rdi)
    jne .Lno_match
    movabsq $0x0000000100050000 + (run_name - data_start), %rdi
    movzbl (%rdi), %eax
    subl $48, %eax
    cmpl $9, %eax
    ja .Lno_match
    ret
/* Read the bounded startup list and retain handles for successfully loaded AEX files. */
.Lload_services:
    movq $7, %rax
    movabsq $0x0000000100050000 + (services_name - data_start), %rdi
    movq $(services_name_end - services_name), %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050000 + (service_buffer - data_start), %r10
    movq $257, %r8
    int $0x80
    cmpq $-2, %rax
    je .Lservices_done /* Missing config means an empty service set. */
    testq %rax, %rax
    js .Lservices_read_error
    jz .Lservices_done
    cmpq $257, %rax
    jae .Lservices_large_error
    movq %rax, %r13
    xorq %r12, %r12
.Lservices_line:
    cmpq %r13, %r12
    jae .Lservices_done
    movq %r12, %r14
.Lservices_scan:
    cmpq %r13, %r12
    jae .Lservices_entry
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    movzbq (%rdi,%r12), %rax
    cmpq $10, %rax
    je .Lservices_entry
    cmpq $13, %rax
    je .Lservices_entry
    incq %r12
    jmp .Lservices_scan
.Lservices_entry:
    movq %r12, %rsi
    subq %r14, %rsi
    testq %rsi, %rsi
    jz .Lservices_next
    cmpq $56, %rsi
    ja .Lservices_item_error
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    cmpl $4, %ecx
    jae .Lservices_item_error
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    addq %r14, %rdi
    cmpq $10, %rsi
    jne .Lservices_create_default
    movabsq $0x0000000100050000 + (compositor_name - data_start), %rsi
    movq $10, %rcx
    repe cmpsb
    jne .Lservices_reload_name
    movq $14, %rax
    movabsq $0x0000000100050000 + (compositor_name - data_start), %rdi
    movq $10, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050000 + (compositor_cap - data_start), %r10
    movq $1, %r8
    int $0x80
    jmp .Lservices_created
.Lservices_reload_name:
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    addq %r14, %rdi
    movabsq $0x0000000100050000 + (supervisor_name - data_start), %rsi
    movq $10, %rcx
    repe cmpsb
    jne .Lservices_default_ten
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rdi
    cmpq $0, (%rdi)
    jne .Lservices_item_error
    movq $14, %rax
    movabsq $0x0000000100050000 + (supervisor_name - data_start), %rdi
    movq $10, %rsi
    movq $13, %rdx /* global READ, EXECUTE, NET */
    movabsq $0x0000000100050000 + (supervisor_cap - data_start), %r10
    movq $2, %r8
    int $0x80
    jmp .Lservices_created
.Lservices_default_ten:
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    addq %r14, %rdi
    movq $10, %rsi
.Lservices_create_default:
    movq $6, %rax
    int $0x80
.Lservices_created:
    testq %rax, %rax
    jle .Lservices_item_error
    movq %rax, %r15
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl (%rdi), %ecx
    movabsq $0x0000000100050000 + (child_handles - data_start), %rdi
    movq %r15, (%rdi,%rcx,8)
    incl %ecx
    movabsq $0x0000000100050000 + (child_count - data_start), %rdi
    movl %ecx, (%rdi)
    movq %r12, %rcx
    subq %r14, %rcx
    cmpq $10, %rcx
    jne .Lservices_report_started
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    addq %r14, %rdi
    movabsq $0x0000000100050000 + (supervisor_name - data_start), %rsi
    movq $10, %rcx
    repe cmpsb
    jne .Lservices_check_compositor
    movabsq $0x0000000100050000 + (supervisor_handle - data_start), %rdi
    movq %r15, (%rdi)
    jmp .Lservices_report_started
.Lservices_check_compositor:
    movabsq $0x0000000100050000 + (service_buffer - data_start), %rdi
    addq %r14, %rdi
    movabsq $0x0000000100050000 + (compositor_name - data_start), %rsi
    movq $10, %rcx
    repe cmpsb
    jne .Lservices_report_started
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq %r15, (%rdi)
    movq $3, %rax
    movq %r15, %rdi
    movabsq $0x0000000100050000 + (control_init - data_start), %rsi
    movq $16, %rdx
    int $0x80
    cmpq $16, %rax
    je .Lservices_report_started
    movabsq $0x0000000100050000 + (compositor_handle - data_start), %rdi
    movq $0, (%rdi)
.Lservices_report_started:
    movabsq $0x0000000100050000 + (service_started - data_start), %rdi
    movq $(service_started_end - service_started), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_item_error:
    pushq %rax
    movabsq $0x0000000100050000 + (service_error - data_start), %rdi
    movq $(service_error_end - service_error), %rsi
    call .Lwrite
    popq %rax
    cmpq $-1, %rax
    je .Lservices_error_permission
    cmpq $-11, %rax
    je .Lservices_error_capacity
    cmpq $-14, %rax
    je .Lservices_error_pointer
    cmpq $-22, %rax
    je .Lservices_error_arguments
    cmpq $-2, %rax
    je .Lservices_error_missing
    cmpq $-8, %rax
    je .Lservices_error_image
    cmpq $-12, %rax
    je .Lservices_error_memory
    cmpq $-13, %rax
    je .Lservices_error_access
    jmp .Lservices_next
.Lservices_error_permission:
    movabsq $0x0000000100050000 + (service_error_permission - data_start), %rdi
    movq $(service_error_permission_end - service_error_permission), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_capacity:
    movabsq $0x0000000100050000 + (service_error_capacity - data_start), %rdi
    movq $(service_error_capacity_end - service_error_capacity), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_pointer:
    movabsq $0x0000000100050000 + (service_error_pointer - data_start), %rdi
    movq $(service_error_pointer_end - service_error_pointer), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_arguments:
    movabsq $0x0000000100050000 + (service_error_arguments - data_start), %rdi
    movq $(service_error_arguments_end - service_error_arguments), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_missing:
    movabsq $0x0000000100050000 + (service_error_missing - data_start), %rdi
    movq $(service_error_missing_end - service_error_missing), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_image:
    movabsq $0x0000000100050000 + (service_error_image - data_start), %rdi
    movq $(service_error_image_end - service_error_image), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_memory:
    movabsq $0x0000000100050000 + (service_error_memory - data_start), %rdi
    movq $(service_error_memory_end - service_error_memory), %rsi
    call .Lwrite
    jmp .Lservices_next
.Lservices_error_access:
    movabsq $0x0000000100050000 + (service_error_access - data_start), %rdi
    movq $(service_error_access_end - service_error_access), %rsi
    call .Lwrite
.Lservices_next:
    cmpq %r13, %r12
    jae .Lservices_done
    incq %r12
    jmp .Lservices_line
.Lservices_read_error:
    movabsq $0x0000000100050000 + (service_read_error - data_start), %rdi
    movq $(service_read_error_end - service_read_error), %rsi
    call .Lwrite
    ret
.Lservices_large_error:
    movabsq $0x0000000100050000 + (service_config_error - data_start), %rdi
    movq $(service_config_error_end - service_config_error), %rsi
    call .Lwrite
.Lservices_done:
    ret

.section .data,"aw",@progbits
data_start:
welcome:
.ascii "AETHER INIT AEX USER MODE OK\n"
welcome_end:
prompt:
.ascii "aether> "
prompt_end:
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
cmd_reboot:
.ascii "reboot"
cmd_reboot_end:
cmd_poweroff:
.ascii "poweroff"
cmd_poweroff_end:
cmd_ls:
.ascii "ls"
cmd_ls_end:
cmd_exit:
.ascii "exit"
cmd_exit_end:
cmd_cat_prefix:
.ascii "cat "
cmd_rename_prefix:
.ascii "rename "
rename_ok:
.ascii "file renamed\n"
rename_ok_end:
rename_error:
.ascii "rename failed\n"
rename_error_end:
delete_ok:
.ascii "file deleted\n"
delete_ok_end:
delete_error:
.ascii "delete failed\n"
delete_error_end:
cat_error:
.ascii "cat failed\n"
cat_error_end:
cmd_run_prefix:
.ascii "run "
run_ok:
.ascii "program exited successfully\n"
run_ok_end:
run_error:
.ascii "program failed\n"
run_error_end:
.space (0x100 - (. - data_start))
line_buffer:
.space 128
list_buffer:
.space 4096
cat_buffer:
.space 256
reboot_error:
.ascii "reboot unavailable\n"
reboot_error_end:
poweroff_error:
.ascii "poweroff unavailable\n"
poweroff_error_end:
help_msg:
.ascii "help version reboot poweroff ls [PATH] cat PATH mkdir PATH rename OLD NEW rm PATH run FILE [ARGS...] start FILE start-read FILE start-net FILE edit FILE settings browse terminal games stage-update status reap wait N stop N exit\n"
help_end:
cmd_start_prefix:
.ascii "start "
cmd_start_read_prefix:
.ascii "start-read "
cmd_start_net_prefix:
.ascii "start-net "
cmd_edit_prefix:
.ascii "edit "
cmd_stage_update:
.ascii "stage-update"
cmd_settings:
.ascii "settings"
cmd_browse:
.ascii "browse"
cmd_wait:
.ascii "wait"
cmd_wait_prefix:
.ascii "wait "
cmd_stop_prefix:
.ascii "stop "
start_ok:
.ascii "child started\n"
start_ok_end:
start_error:
.ascii "start failed\n"
start_error_end:
wait_ok:
.ascii "all children exited successfully\n"
wait_ok_end:
wait_error:
.ascii "wait failed\n"
wait_error_end:
.balign 8
wait_selected_ok:
.ascii "selected child exited successfully\n"
wait_selected_ok_end:
stop_ok:
.ascii "child stopped\n"
stop_ok_end:
stop_exited:
.ascii "child already exited\n"
stop_exited_end:
stop_error:
.ascii "stop failed\n"
stop_error_end:
.balign 8
child_count:
.long 0
.balign 8
child_handles:
.quad 0, 0, 0, 0
.balign 8
child_snapshot:
.zero 96
.balign 8
compositor_handle:
.quad 0
compositor_name:
.ascii "compositor"
cmd_status:
.ascii "status"
status_empty:
.ascii "no children\n"
status_empty_end:
status_error:
.ascii "child status failed\n"
status_error_end:
status_ready:
.ascii "READY  "
status_running:
.ascii "RUNNING"
status_blocked:
.ascii "BLOCKED"
status_exited:
.ascii "EXITED "
status_line:
.ascii "child ?: ???????\n"
cmd_reap:
.ascii "reap"
reap_done:
.ascii "reaped exited children\n"
reap_done_end:
reap_empty:
.ascii "no exited children\n"
reap_empty_end:
reap_error:
.ascii "reap completed with errors\n"
reap_error_end:
services_name:
.ascii "services.cfg"
services_name_end:
service_started:
.ascii "service started\n"
service_started_end:
service_error:
.ascii "service entry skipped\n"
service_error_end:
.balign 8
service_error_permission:
.ascii "service error: permission denied\n"
service_error_permission_end:
service_error_capacity:
.ascii "service error: task capacity\n"
service_error_capacity_end:
service_error_pointer:
.ascii "service error: invalid user pointer\n"
service_error_pointer_end:
service_error_arguments:
.ascii "service error: invalid arguments\n"
service_error_arguments_end:
service_error_missing:
.ascii "service error: AEX unavailable\n"
service_error_missing_end:
service_error_image:
.ascii "service error: invalid AEX image\n"
service_error_image_end:
service_error_memory:
.ascii "service error: task memory\n"
service_error_memory_end:
service_error_access:
.ascii "service error: executable access\n"
service_error_access_end:
service_config_error:
.ascii "service config exceeds 256 bytes\n"
service_config_error_end:
service_read_error:
.ascii "service config read failed\n"
service_read_error_end:
service_buffer:
.space 257
.balign 8
editor_name:
.ascii "editor"
.balign 8
editor_path_length:
.quad 0
.balign 8
update_stage_name:
.ascii "update-stage"
.balign 8
update_stage_caps:
.ascii "update.pkg"
.space 46
.long 10, 1
.ascii "candidate.pkg"
.space 43
.long 13, 3
.ascii "candidate.0"
.space 45
.long 11, 3
.ascii "candidate.1"
.space 45
.long 11, 3
.ascii "candidate.2"
.space 45
.long 11, 3
.ascii "candidate.3"
.space 45
.long 11, 3
.ascii "candidate.4"
.space 45
.long 11, 3
.ascii "candidate.5"
.space 45
.long 11, 3
.balign 8
games_name:
.ascii "games"
terminal_name:
.ascii "terminal"
settings_name:
.ascii "settings"
settings_cap:
.ascii "desktop.cfg"
.space 45
.long 11, 3
.balign 8
browser_name:
.ascii "browser"
browser_cap:
.ascii "network"
.space 49
.long 7, 4
ipv6_control_name:
.ascii "ipv6-control.aex"
neighbor_name:
.ascii "neighbor"
network_iid_cap:
.ascii "ipv6-iid.key"
.space 44
.long 12, 1
compositor_cap:
.ascii "desktop.cfg"
.space 45
.long 11, 1
control_init:
.long 0x41535431, 1
.quad 0
control_settings:
.long 0x41535431, 2
.quad 0
.balign 8
supervisor_handle:
.quad 0
supervisor_name:
.ascii "supervisor"
supervisor_cap:
.ascii "supervisor.log"
.space 42
.long 14, 3
.ascii "ipv6-iid.key"
.space 44
.long 12, 3
cmd_svc_status:
.ascii "svc status"
cmd_svc_shutdown:
.ascii "svc shutdown"
cmd_svc_boot:
.ascii "svc boot"
cmd_svc_stop:
.ascii "svc stop "
cmd_svc_start:
.ascii "svc start "
cmd_svc_restart:
.ascii "svc restart "
svc_ok:
.ascii "service request sent\n"
svc_ok_end:
svc_error:
.ascii "service request failed\n"
svc_error_end:
.balign 8
svc_message:
.space 64
.balign 8
desktop_message:
.space 64
desktop_sender:
.quad 0
desktop_pending:
.long 0
desktop_newline:
.ascii "\n"
desktop_files_command:
.ascii "start-read file-manager.aex"
desktop_files_end:
desktop_edit_command:
.ascii "edit notes.txt"
desktop_edit_end:
root_path:
.ascii "/"
mkdir_ok:
.ascii "directory created\n"
mkdir_ok_end:
mkdir_error:
.ascii "mkdir failed\n"
mkdir_error_end:
.balign 8
run_name:
.space 128
run_name_length:
.long 0
.balign 8
run_args:
.long 0, 0
.space 512
rename_destination:
.space 128
run_parse_char:
.byte 0
parse_allow_single:
.long 0
