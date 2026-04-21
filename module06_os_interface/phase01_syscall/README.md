# Phase 01 — 系统调用（Syscall）深度解析

## 概述

本 Phase 从最底层出发，绕过 glibc，直接用 `syscall` 指令与 Linux 内核通信。通过手写汇编（`hello_syscall.s`）和内联汇编（`syscall_wrapper.hpp`）两种方式实现 `write`、`read`、`exit` 系统调用，深入理解用户态到内核态的完整切换过程。

---

## 1. 为什么需要系统调用

用户程序运行在 CPU 的**用户态**（Ring 3），无法直接访问硬件资源或操作系统内部数据结构。当需要写文件、分配内存、创建进程时，必须通过**系统调用**请求内核代为执行。

```
┌─────────────────────────────────────────────────────────┐
│                    用户空间 (Ring 3)                      │
│                                                         │
│   应用代码                                               │
│     │                                                   │
│     ▼                                                   │
│   glibc (可选)   ← 大多数程序经由此层                    │
│     │                                                   │
│     ▼                                                   │
│   syscall 指令   ← 本 Phase 在这里直接插入                │
│     │                                                   │
├─────┼───────────────────────────────────────────────────┤
│     │         特权级切换 Ring 3 → Ring 0                 │
├─────┼───────────────────────────────────────────────────┤
│     ▼                                                   │
│   内核空间 (Ring 0)                                      │
│   entry_SYSCALL_64 → sys_call_table[rax] → 实现         │
└─────────────────────────────────────────────────────────┘
```

**为什么不能直接访问硬件？**
- CPU 有保护模式，Ring 3 代码执行特权指令会触发 #GP（General Protection Fault）
- 若允许用户代码直接操作硬件，一个程序可以破坏整个系统
- 系统调用是唯一受控的"门"

---

## 2. syscall 指令 vs int 0x80

| 特性 | `syscall` (x86-64) | `int 0x80` (x86 遗留) |
|------|-------------------|----------------------|
| 引入时间 | x86-64 / AMD64 | i386 |
| 实现机制 | 专用快速通道（MSR） | 通用中断门（IDT） |
| 速度 | ~100-200 ns | ~300-500 ns |
| 64 位地址支持 | 完整 | 截断为 32 位（危险！） |
| 保存信息 | rcx=rip, r11=rflags | 完整上下文压栈 |
| 内核入口 | `MSR_LSTAR` 指向的地址 | IDT[0x80] |
| 适用场景 | 64 位程序（推荐） | 32 位兼容程序 |

`syscall` 通过 MSR（Model Specific Register）绕过了中断描述符表的查找，直接跳转到预设的内核入口，因此比 `int 0x80` 快数倍。

---

## 3. x86-64 系统调用 ABI 详解

### 3.1 寄存器分配

```
syscall 指令约定（Linux x86-64 ABI）：

  rax  = 系统调用号           ← 调用前设置
  rdi  = 第 1 个参数
  rsi  = 第 2 个参数
  rdx  = 第 3 个参数
  r10  = 第 4 个参数  ← 注意：不是 rcx！
  r8   = 第 5 个参数
  r9   = 第 6 个参数

  rax  = 返回值               ← 调用后读取
         (负值 = -errno，表示错误)

  破坏：rcx（保存了用户态 rip）
        r11（保存了用户态 rflags）
```

> **核心陷阱**：函数调用 ABI（System V AMD64）的第 4 个参数是 `rcx`，但**系统调用 ABI** 的第 4 个参数是 `r10`。这是因为 `syscall` 指令执行时会把 `rip` 存入 `rcx`，把 `rflags` 存入 `r11`，所以这两个寄存器无法用于参数传递。

### 3.2 与函数调用 ABI 的对比

```
函数调用 ABI (System V AMD64):    系统调用 ABI:
  arg1: rdi                         arg1: rdi    (相同)
  arg2: rsi                         arg2: rsi    (相同)
  arg3: rdx                         arg3: rdx    (相同)
  arg4: rcx    ← 不同!              arg4: r10    ← 不同!
  arg5: r8                          arg5: r8     (相同)
  arg6: r9                          arg6: r9     (相同)
  返回: rax                         返回: rax    (相同)
```

glibc 的系统调用包装器内部会把 `rcx` 的值移动到 `r10` 再执行 `syscall`。

---

## 4. syscall 指令执行流程（硬件视角）

```mermaid
sequenceDiagram
    participant User as 用户态程序 (Ring 3)
    participant CPU as CPU 硬件
    participant Kernel as 内核 (Ring 0)

    User->>CPU: syscall 指令
    Note over CPU: rcx ← rip（保存返回地址）
    Note over CPU: r11 ← rflags（保存标志）
    Note over CPU: rip ← MSR_LSTAR（内核入口）
    Note over CPU: CS/SS 切换为内核段描述符
    CPU->>Kernel: 进入 entry_SYSCALL_64
    Note over Kernel: swapgs（切换 gs 寄存器）
    Note over Kernel: 保存用户栈指针，切换到内核栈
    Note over Kernel: 保存全部寄存器到 pt_regs 结构
    Note over Kernel: 调用 sys_call_table[rax]()
    Note over Kernel: 执行实际系统调用逻辑
    Note over Kernel: 恢复寄存器
    Kernel->>CPU: sysretq 指令
    Note over CPU: rip ← rcx（恢复返回地址）
    Note over CPU: rflags ← r11（恢复标志）
    Note over CPU: CS/SS 切换回用户段描述符
    CPU->>User: 继续执行，rax = 返回值
```

---

## 5. 内联汇编实现解析

### 5.1 sys_write 完整注解

```cpp
inline long sys_write(int fd, const void* buf, size_t count) {
    long ret;
    asm volatile (
        "syscall"
        : "=a"(ret)              // 输出约束: "a" = rax，= 表示只写
        : "0"(1L),               // 输入约束: "0" 表示与第0个输出用同一寄存器(rax)
          "D"((long)fd),         // "D" = rdi，第1参数
          "S"(buf),              // "S" = rsi，第2参数
          "d"((long)count)       // "d" = rdx，第3参数
        : "rcx", "r11", "memory" // clobber: 告诉编译器这些寄存器/内存被修改了
    );
    return ret;
}
```

**`asm volatile` 关键字的作用：**
- `volatile` 防止编译器认为该汇编"无副作用"而将其删除或重排
- 没有 `volatile`，编译器可能把相同参数的两次 `sys_write` 合并为一次

**`"memory"` clobber 的作用：**
- 告诉编译器内存可能被修改（`write` 会读取 buf 指向的内存）
- 防止编译器把内存读取优化为只读寄存器中的缓存值
- 等效于一个内存屏障（memory barrier）

### 5.2 sys_exit 的特殊处理

```cpp
inline void sys_exit(int code) {
    asm volatile (
        "syscall"
        :                       // 无输出（不会返回）
        : "a"(60L), "D"((long)code)
        : "rcx", "r11"
    );
    __builtin_unreachable();    // 告诉编译器此处不可达，消除警告
}
```

`__builtin_unreachable()` 是 GCC 提示编译器的 hint，其后的代码不会被执行，这样编译器不会为函数末尾生成不必要的 epilogue。

### 5.3 GCC 内联汇编约束速查

| 约束字母 | 对应寄存器 | 用途 |
|---------|-----------|------|
| `a` | rax/eax | 累加器，系统调用号/返回值 |
| `b` | rbx/ebx | 基址寄存器 |
| `c` | rcx/ecx | 计数器 |
| `d` | rdx/edx | 数据/第3参数 |
| `S` | rsi/esi | 源索引/第2参数 |
| `D` | rdi/edi | 目的索引/第1参数 |
| `r` | 任意通用寄存器 | 通用 |
| `m` | 内存操作数 | 内存 |
| `i` | 立即数 | 常量 |

---

## 6. 纯汇编实现：hello_syscall.s

```nasm
.intel_syntax noprefix    ; 使用 Intel 语法（与 AT&T 语法不同）
.global _start            ; 声明入口点（替代 main）
.text

_start:
    mov rax, 1              ; SYS_write = 1
    mov rdi, 1              ; fd = 1 (stdout)
    lea rsi, [rip + msg]    ; buf: RIP相对寻址（位置无关代码）
    mov rdx, 13             ; count = 13 字节
    syscall                 ; 陷入内核

    mov rax, 60             ; SYS_exit = 60
    xor rdi, rdi            ; status = 0（xor 比 mov rdi,0 更短）
    syscall                 ; 不会返回

.section .rodata
msg: .ascii "Hello, World\n"
```

**关键点：`lea rsi, [rip + msg]`**
- 使用 RIP 相对寻址，是 x86-64 位置无关代码（PIC）的标准做法
- `rip` 指向下一条指令，`msg` 是标号的地址，差值是常量
- 编译器/链接器在生成代码时填入正确的偏移量

**编译不链接 libc：**
```bash
gcc -nostdlib -static hello_syscall.s -o hello_syscall
# 或者分步：
as -o hello.o hello_syscall.s
ld -o hello hello.o
```

---

## 7. 常用系统调用编号表（x86-64 Linux）

| 编号 | 名称 | 函数签名 | 常见用途 |
|------|------|---------|---------|
| 0 | `read` | `ssize_t read(int fd, void *buf, size_t n)` | 读文件/管道/socket |
| 1 | `write` | `ssize_t write(int fd, const void *buf, size_t n)` | 写文件/终端 |
| 2 | `open` | `int open(const char *path, int flags, ...)` | 打开文件 |
| 3 | `close` | `int close(int fd)` | 关闭文件 |
| 9 | `mmap` | `void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)` | 内存映射 |
| 10 | `mprotect` | `int mprotect(void *addr, size_t len, int prot)` | 修改内存保护 |
| 11 | `munmap` | `int munmap(void *addr, size_t len)` | 解除内存映射 |
| 12 | `brk` | `int brk(void *addr)` | 调整堆边界 |
| 39 | `getpid` | `pid_t getpid(void)` | 获取进程 ID |
| 56 | `clone` | 复杂 | 创建线程/进程 |
| 57 | `fork` | `pid_t fork(void)` | 复制进程 |
| 59 | `execve` | `int execve(const char *path, char *const argv[], char *const envp[])` | 执行程序 |
| 60 | `exit` | `void exit(int status)` | 退出当前线程 |
| 202 | `futex` | `long futex(int *uaddr, int op, int val, ...)` | 用户态互斥量 |
| 228 | `clock_gettime` | `int clock_gettime(clockid_t clk, struct timespec *tp)` | 高精度时钟 |
| 231 | `exit_group` | `void exit_group(int status)` | 退出进程组 |

完整列表：`/usr/include/asm/unistd_64.h` 或 `ausyscall --dump`

---

## 8. vDSO：不陷入内核的"系统调用"

### 8.1 背景

`gettimeofday` 和 `clock_gettime` 每秒可能被调用数百万次。如果每次都要完整的 Ring 3 → Ring 0 → Ring 3 切换（约 200ns），累计开销不可忽视。

### 8.2 vDSO 原理

Linux 内核把一小段代码和数据（包含当前时间的共享内存）映射到每个进程地址空间的**只读页**，称为 vDSO（Virtual Dynamic Shared Object）。

```
普通系统调用路径：
  clock_gettime() → syscall → 内核处理 → sysret  ≈ 100-300 ns

vDSO 路径：
  clock_gettime() → 读取内核映射的共享内存页    ≈ 5-20 ns
                    （无需权限切换！）
```

### 8.3 查看 vDSO 映射

```bash
cat /proc/self/maps | grep vdso
# 7ffee2d4f000-7ffee2d51000 r-xp 00000000 00:00 0  [vdso]

# 用 objdump 查看 vDSO 导出的函数
objdump -T /proc/self/mem  # 或保存 vDSO 段后分析
```

### 8.4 哪些调用被 vDSO 优化

| 系统调用 | vDSO 优化 | 说明 |
|---------|-----------|------|
| `gettimeofday` | 是 | 读共享时间页 |
| `clock_gettime(CLOCK_REALTIME)` | 是 | 同上 |
| `clock_gettime(CLOCK_MONOTONIC)` | 是 | 读 TSC |
| `getcpu` | 是 | 读 per-CPU 数据 |
| `time` | 是 | 读共享时间页 |
| `open`、`write` 等 | 否 | 必须陷入内核 |

---

## 9. strace：系统调用追踪工具

`strace` 利用 `ptrace` 系统调用，在被追踪进程每次执行系统调用时暂停，记录参数和返回值。

```bash
# 基本用法
strace ./test_syscall

# 只追踪特定系统调用
strace -e trace=write,read,mmap ./test_syscall

# 统计各系统调用次数和耗时
strace -c ./test_syscall

# 追踪正在运行的进程
strace -p $(pgrep my_process)

# 输出到文件（stderr 默认）
strace -o trace.log ./test_syscall

# 显示时间戳
strace -t ./test_syscall

# 跟随子进程
strace -f ./test_syscall
```

典型输出示例：
```
execve("./test_syscall", ["./test_syscall"], 0x7ffe... /* 23 vars */) = 0
mmap(NULL, 4096, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0) = 0x7f...
write(1, "SYS_write test\n", 15)        = 15
write(2, "", 0)                         = 0
exit_group(0)                           = ?
+++ exited with 0 +++
```

---

## 10. 错误处理约定

系统调用返回负值时，表示出错，负值的绝对值是 `errno` 错误码：

```cpp
long ret = sys_write(1, buf, len);
if (ret < 0) {
    // -ret 是错误码，例如 -EBADF = -9
    errno = (int)(-ret);
    perror("write failed");
}
```

glibc 包装器自动做了这个转换，而直接调用 `syscall` 需要手动处理。

常见错误码：

| 错误码 | 值 | 含义 |
|-------|-----|------|
| EPERM | 1 | 操作不允许 |
| ENOENT | 2 | 文件不存在 |
| EBADF | 9 | 文件描述符无效 |
| ENOMEM | 12 | 内存不足 |
| EACCES | 13 | 权限不足 |
| EINVAL | 22 | 参数无效 |

---

## 11. 实验与验证

### 实验 1：观察 rcx/r11 被破坏

```cpp
uint64_t rcx_val = 0xDEADBEEF, r11_val = 0xCAFEBABE;
asm volatile(
    "mov rcx, %0\n"
    "mov r11, %1\n"
    "mov rax, 39\n"   // SYS_getpid
    "syscall\n"
    "mov %0, rcx\n"   // 读回 rcx
    "mov %1, r11\n"   // 读回 r11
    : "+r"(rcx_val), "+r"(r11_val) :: "rax"
);
// rcx_val 现在等于 syscall 后的 rip（下一条指令地址）
// r11_val 现在等于 syscall 前的 rflags
printf("rcx after syscall: 0x%lx\n", rcx_val);
printf("r11 after syscall: 0x%lx\n", r11_val);
```

### 实验 2：测量系统调用延迟

```cpp
#include <time.h>
struct timespec t1, t2;
clock_gettime(CLOCK_MONOTONIC, &t1);
const int N = 100000;
for (int i = 0; i < N; i++) {
    sys_write(1, "", 0);  // 空写，最小内核开销
}
clock_gettime(CLOCK_MONOTONIC, &t2);
long ns = (t2.tv_sec - t1.tv_sec) * 1000000000L + (t2.tv_nsec - t1.tv_nsec);
printf("平均每次 syscall: %ld ns\n", ns / N);
// 典型结果：100-300 ns（取决于 CPU 型号和 Meltdown/Spectre 缓解措施）
```

### 实验 3：用 strace 对比有无 glibc

```bash
# 观察纯汇编程序（只有 2 个系统调用）
strace ./hello_syscall 2>&1 | wc -l

# 观察普通 C 程序（printf("Hello\n") 会触发更多系统调用）
strace ./hello_c 2>&1 | wc -l
```

---

## 12. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 第 4 参数用 r10 | 系统调用 ABI 与函数调用 ABI 不同 |
| rcx 和 r11 会被破坏 | syscall 指令内部使用它们保存状态 |
| 错误返回负的 errno | 需要手动将 -ret 转为 errno |
| `volatile` 必加 | 防止编译器消除内联汇编 |
| `"memory"` clobber | 防止编译器缓存内存值 |
| `__builtin_unreachable()` | 用于 exit 类不返回的系统调用 |
| vDSO 无需 syscall | gettimeofday 等不走中断门 |

---

## 构建与运行

```bash
# 在 module06_os_interface 根目录
cmake -B build && cmake --build build -j$(nproc)

# 运行测试（GTest）
./build/phase01_syscall/test_syscall

# 纯汇编版（不依赖 libc）
gcc -nostdlib -static \
    module06_os_interface/phase01_syscall/hello_syscall.s \
    -o hello_syscall
./hello_syscall

# 用 strace 观察
strace ./hello_syscall
strace -c ./build/phase01_syscall/test_syscall
```
