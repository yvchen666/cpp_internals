# Module 06 — OS Interface（操作系统接口）

## 模块简介

本模块深入 Linux 操作系统与用户态程序之间的接口层，从系统调用的底层机制出发，逐步覆盖内存管理、进程信号、线程同步、栈展开、动态链接注入六大核心主题。每个 Phase 都直接调用内核接口，不依赖高层抽象，揭示 libc、pthread、libstdc++ 的底层工作原理。

---

## 模块架构

```mermaid
graph TD
    A[Phase 01: syscall<br/>系统调用机制] --> B[Phase 02: mmap_allocator<br/>内存管理]
    A --> C[Phase 03: process_signal<br/>进程与信号]
    A --> D[Phase 04: thread_sync<br/>线程同步/futex]
    B --> E[Phase 05: stack_unwind<br/>栈展开/DWARF]
    C --> E
    D --> F[Phase 06: ld_preload<br/>动态链接注入]
    B --> F

    style A fill:#4a90d9,color:#fff
    style B fill:#5ba85a,color:#fff
    style C fill:#d4884a,color:#fff
    style D fill:#9b59b6,color:#fff
    style E fill:#e74c3c,color:#fff
    style F fill:#1abc9c,color:#fff
```

---

## 各 Phase 概览

| Phase | 主题 | 核心技术 | 关键文件 |
|-------|------|---------|---------|
| 01 | 系统调用 | inline asm, syscall ABI | `syscall_wrapper.hpp`, `hello_syscall.s` |
| 02 | mmap 分配器 | mmap, freelist, first-fit | `allocator.hpp` |
| 03 | 进程与信号 | fork/exec/wait, sigaction | `signal_demo.cpp` |
| 04 | 线程同步 | futex, 三状态 mutex | `futex_mutex.hpp` |
| 05 | 栈展开 | libunwind, .eh_frame, CFI | `backtrace.cpp` |
| 06 | LD_PRELOAD | dlsym, 符号插入, 内存钩子 | `malloc_hook.cpp` |

---

## Phase 01 — 系统调用

**核心思想**：绕过 glibc，直接用 `syscall` 指令与内核通信。

```
用户态 ──syscall指令──▶ 内核态（Ring 3 → Ring 0）
  rax = 系统调用号
  rdi/rsi/rdx/r10/r8/r9 = 参数
  rax = 返回值（负值 = -errno）
  rcx, r11 被 syscall 指令破坏（保存 rip/rflags）
```

关键要点：
- `syscall` 比 `int 0x80` 快 2-5 倍（专用快速通道）
- 第 4 个参数用 `r10`，不是 `rcx`（与函数调用 ABI 不同）
- `vDSO`：`gettimeofday` 等不需要陷入内核，直接读映射内存

---

## Phase 02 — mmap 内存分配器

**核心思想**：用 `mmap` 向 OS 申请大块内存，用 freelist 管理小分配。

```
MmapAllocator 设计：
  grow():      mmap 4MB 匿名私有内存
  allocate():  first-fit 搜索 freelist，必要时 grow()
  deallocate(): 插回 freelist 头部（O(1)）

块布局: [FreeBlock header: size + next*] [用户数据区]
```

关键要点：
- `mmap` 是惰性分配——虚拟地址立即返回，物理页按需分配
- 对齐到 8 字节：`align8(n) = (n+7) & ~7`
- 未实现相邻块合并（生产级分配器如 dlmalloc 需要此功能）

---

## Phase 03 — 进程与信号

**核心思想**：进程生命周期（fork/exec/wait）和信号处理（sigaction/SA_SIGINFO）。

```
fork()          — 写时复制（COW），子进程共享父进程内存直到写入
exec()          — 替换进程映像，继承 PID 和 FD
waitpid()       — 回收子进程状态，避免僵尸进程
sigaction()     — 注册信号处理函数，SA_SIGINFO 获取 si_addr
```

关键要点：
- 信号处理函数只能调用 async-signal-safe 函数（用 `write` 不用 `printf`）
- 用 `_exit()` 而非 `exit()`（后者会刷 stdio 缓冲区）
- `SIGKILL`/`SIGSTOP` 不可捕获

---

## Phase 04 — 线程同步（futex）

**核心思想**：无竞争时纯用户态操作（零系统调用），有竞争时才陷入内核。

```
三状态 futex mutex:
  0 = unlocked
  1 = locked, no waiters     ← unlock 无需系统调用
  2 = locked, has waiters    ← unlock 需要 FUTEX_WAKE

lock()  无竞争: CAS(0→1)        → 直接返回，0 syscalls
        有竞争: CAS(→2) + FUTEX_WAIT → 陷入内核等待

unlock() state==1: store(0)          → 直接返回，0 syscalls
         state==2: store(0)+FUTEX_WAKE → 陷入内核唤醒
```

关键要点：
- `FUTEX_WAIT` 传入 `val` 参数防止错过唤醒的竞争条件
- `lock` 用 `acquire`，`unlock` 用 `release` 内存序
- 无竞争时性能约 5-20 ns，接近自旋锁

---

## Phase 05 — 栈展开

**核心思想**：使用 DWARF `.eh_frame` 数据，无需帧指针链即可精确展开调用栈。

```
libunwind API:
  unw_getcontext(&uc)         — 捕获当前寄存器状态
  unw_init_local(&cursor, &uc) — 初始化展开游标
  unw_step(&cursor)           — 向调用者方向移动一帧
  unw_get_reg(&cursor, IP/SP) — 读取当前帧的寄存器
  unw_get_proc_name(...)      — 获取函数名和偏移量
```

关键要点：
- `.eh_frame` 段记录了每个地址处如何恢复寄存器（CFI 指令）
- `-fno-omit-frame-pointer` 使 perf/gdb 可以用更简单的 RBP 链展开
- C++ 异常传播也使用同一套 DWARF 机制（`_Unwind_RaiseException`）

---

## Phase 06 — LD_PRELOAD 拦截

**核心思想**：利用动态链接器的符号查找顺序，把自定义库插到搜索链最前面。

```
符号查找顺序: LD_PRELOAD → DT_NEEDED → libc

关键技术:
  LD_PRELOAD=./hook.so ./app    — 注入共享库
  dlsym(RTLD_NEXT, "malloc")   — 获取下一个 malloc（真正的 libc 版本）
  extern "C" void* malloc(...)  — 拦截函数（extern "C" 防止 mangling）
  __attribute__((constructor))  — 库加载时初始化
  __attribute__((destructor))   — 程序退出时输出统计
```

关键要点：
- setuid 程序忽略 `LD_PRELOAD`（安全防护）
- `calloc` 初始化期间可能被 `dlsym` 内部调用，需要 fallback 实现
- 原子操作（`__sync_fetch_and_add`）保证多线程计数正确性

---

## 知识依赖图

```
syscall 基础
    │
    ├──▶ mmap → 内存分配器设计（ptmalloc 原理）
    │
    ├──▶ fork/exec/wait → 信号处理 → async-signal-safe
    │
    ├──▶ futex → 三状态 mutex → 条件变量 → pthread 原理
    │
    ├──▶ DWARF .eh_frame → 栈展开 → C++ 异常传播原理
    │
    └──▶ ELF 符号表 → PLT/GOT → LD_PRELOAD → 动态链接原理
```

---

## 构建与运行

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module06_os_interface

# 构建所有 Phase
cmake -B build && cmake --build build -j$(nproc)

# 分别运行各 Phase 测试
./build/phase01_syscall/test_syscall
./build/phase02_mmap_allocator/test_allocator
./build/phase03_process_signal/signal_demo
./build/phase04_thread_sync/test_futex
./build/phase05_stack_unwind/backtrace

# Phase 06: 构建动态库并注入
# (需要 -ldl 链接)
./build/phase06_ld_preload/build_and_test.sh  # 或参见 phase06 README

# 依赖项
sudo apt install libunwind-dev    # Phase 05 需要
```

---

## 深入阅读

- [Linux man pages](https://man7.org/linux/man-pages/) — syscall(2), mmap(2), sigaction(2), futex(7)
- [Ulrich Drepper: Futex Are Tricky](https://dept-info.labri.fr/~denis/Enseignement/2016-POR/Additional/01-futex.pdf) — futex 三状态设计原论文
- [Linux x86-64 syscall ABI](https://raw.githubusercontent.com/wiki/hjl-tools/x86-psABI/x86-64-psABI-1.0.pdf) — System V AMD64 ABI
- [DWARF 4 Standard](https://dwarfstd.org/doc/DWARF4.pdf) — .eh_frame 格式规范
- [How to write shared libraries](https://www.akkadia.org/drepper/dsohowto.pdf) — Ulrich Drepper，LD_PRELOAD 和 ELF 符号解析
