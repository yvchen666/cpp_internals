# Phase 01 — 系统调用

## 一、系统调用的完整过程

```mermaid
sequenceDiagram
    participant User as 用户态程序
    participant Glibc as glibc wrapper
    participant CPU as CPU (syscall指令)
    participant Kernel as 内核

    User->>Glibc: write(fd, buf, n)
    Glibc->>Glibc: mov rax, 1 (SYS_write)
    Glibc->>Glibc: mov rdi, fd
    Glibc->>Glibc: mov rsi, buf
    Glibc->>Glibc: mov rdx, n
    Glibc->>CPU: syscall 指令
    CPU->>CPU: 特权级从 Ring3 → Ring0
    CPU->>Kernel: 跳转到内核入口 entry_SYSCALL_64
    Kernel->>Kernel: 执行 sys_write
    Kernel-->>CPU: 返回结果到 rax
    CPU->>CPU: 特权级从 Ring0 → Ring3
    CPU-->>Glibc: rax = 写入字节数 (或负数=错误码)
    Glibc-->>User: return n (或设置 errno)
```

---

## 二、x86-64 系统调用约定

```
syscall 指令约定（Linux x86-64 ABI）：

RAX  = 系统调用号
RDI  = 第1个参数
RSI  = 第2个参数
RDX  = 第3个参数
R10  = 第4个参数  (注意：不是RCX！因为syscall会破坏RCX)
R8   = 第5个参数
R9   = 第6个参数

返回值: RAX (负数表示错误，-errno)
syscall 会破坏: RCX, R11 (保存了 RIP 和 RFLAGS)
```

---

## 三、常用系统调用号

| 号码 | 名称 | 参数 | 用途 |
|------|------|------|------|
| 0 | read | fd, buf, count | 读文件 |
| 1 | write | fd, buf, count | 写文件 |
| 2 | open | path, flags, mode | 打开文件 |
| 3 | close | fd | 关闭文件 |
| 9 | mmap | addr, len, prot, flags, fd, off | 内存映射 |
| 11 | munmap | addr, len | 解除映射 |
| 12 | brk | addr | 调整堆边界 |
| 60 | exit | code | 退出进程 |
| 231 | exit_group | code | 退出进程组 |

---

## 四、直接使用 syscall 的示例

```nasm
; hello_syscall.s — 不用 libc，直接调用 syscall
.intel_syntax noprefix
.global _start

_start:
    ; write(1, msg, 13)
    mov rax, 1          ; SYS_write = 1
    mov rdi, 1          ; fd = 1 (stdout)
    lea rsi, [rip+msg]  ; buf = &msg
    mov rdx, 13         ; count = 13
    syscall             ; 进入内核

    ; exit(0)
    mov rax, 60         ; SYS_exit = 60
    xor rdi, rdi        ; status = 0
    syscall

msg: .ascii "Hello, World\n"
```

```bash
# 编译（注意：不链接 libc，直接从 _start 开始）
as -o hello.o hello_syscall.s
ld -o hello hello.o     # 不用 gcc/g++
./hello
```

---

## 五、strace 使用方法

```bash
# 追踪所有系统调用
strace ./program

# 只显示特定系统调用
strace -e trace=read,write ./program

# 统计系统调用次数和时间
strace -c ./program

# 示例输出：
# execve("./program", ["./program"], ...) = 0
# write(1, "Hello\n", 6)   = 6
# exit_group(0)             = ?
```

---

## 六、运行实验

```bash
cd phase01_syscall && make
./hello_syscall           # 汇编版 hello world
./test_syscall            # C++ inline asm 版
strace ./hello_syscall    # 观察系统调用
```
