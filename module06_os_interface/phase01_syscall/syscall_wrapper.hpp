#pragma once
#include <cstddef>
#include <cstdint>

// Inline asm syscall wrappers
// These bypass glibc to call the kernel directly

inline long sys_write(int fd, const void* buf, size_t count) {
    long ret;
    asm volatile (
        "syscall"
        : "=a"(ret)
        : "0"(1L),           // rax = SYS_write = 1
          "D"((long)fd),     // rdi = fd
          "S"(buf),          // rsi = buf
          "d"((long)count)   // rdx = count
        : "rcx", "r11", "memory"  // syscall clobbers rcx and r11
    );
    return ret;
}

inline long sys_read(int fd, void* buf, size_t count) {
    long ret;
    asm volatile (
        "syscall"
        : "=a"(ret)
        : "0"(0L), "D"((long)fd), "S"(buf), "d"((long)count)
        : "rcx", "r11", "memory"
    );
    return ret;
}

inline void sys_exit(int code) {
    asm volatile (
        "syscall"
        :
        : "a"(60L), "D"((long)code)
        : "rcx", "r11"
    );
    __builtin_unreachable();
}
