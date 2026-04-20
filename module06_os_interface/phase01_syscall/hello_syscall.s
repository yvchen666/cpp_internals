; hello_syscall.s — 不用 libc，直接 syscall
.intel_syntax noprefix
.global _start
.text

_start:
    ; write(1, msg, 13)
    mov rax, 1              ; SYS_write = 1
    mov rdi, 1              ; fd = stdout
    lea rsi, [rip + msg]    ; buf = &msg
    mov rdx, 13             ; count = 13
    syscall

    ; exit(0)
    mov rax, 60             ; SYS_exit = 60
    xor rdi, rdi            ; status = 0
    syscall

.section .rodata
msg: .ascii "Hello, World\n"
