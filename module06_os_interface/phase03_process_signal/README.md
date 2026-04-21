# Phase 03 — 进程、信号与异常处理

## 概述

本 Phase 演示 Linux 进程模型的核心机制：`fork`/`exec`/`wait` 构成的进程生命周期管理，以及信号（Signal）机制在进程间通信和异常处理中的应用。核心示例包括：捕获 `SIGSEGV`（段错误）并安全打印错误地址，以及 `fork` 后执行 `ls` 命令的父子进程模型。

---

## 1. 信号的本质：异步通知机制

### 1.1 什么是信号

信号是 Linux 内核向进程发送**异步通知**的机制。它类似于硬件中断，但作用在进程层面：

```
┌──────────────────────────────────────────────────────┐
│   信号来源                                            │
│                                                      │
│  硬件异常 ──▶ 内核 ──▶ SIGSEGV（访问非法内存）         │
│  按下 Ctrl+C ──▶ 内核 ──▶ SIGINT（中断信号）           │
│  kill(pid, sig) ──▶ 目标进程 ──▶ 指定信号              │
│  定时器到期 ──▶ 内核 ──▶ SIGALRM                      │
│                                                      │
│   进程对信号的三种响应：                               │
│   1. 默认行为（Default）：通常是终止进程               │
│   2. 忽略（Ignore）：SIG_IGN                          │
│   3. 捕获（Catch）：执行自定义处理函数                  │
└──────────────────────────────────────────────────────┘
```

### 1.2 常用信号表

| 信号 | 编号 | 默认行为 | 常见触发原因 |
|------|------|---------|------------|
| `SIGINT` | 2 | 终止 | Ctrl+C |
| `SIGILL` | 4 | 终止+core | 非法指令 |
| `SIGABRT` | 6 | 终止+core | `abort()` 调用 |
| `SIGFPE` | 8 | 终止+core | 浮点异常（除以零等） |
| `SIGKILL` | 9 | 终止 | **不可捕获/忽略** |
| `SIGSEGV` | 11 | 终止+core | 段错误（非法内存访问） |
| `SIGPIPE` | 13 | 终止 | 向已关闭的管道写入 |
| `SIGALRM` | 14 | 终止 | `alarm()` 定时器 |
| `SIGTERM` | 15 | 终止 | `kill` 默认信号，可捕获 |
| `SIGCHLD` | 17 | 忽略 | 子进程状态改变 |
| `SIGSTOP` | 19 | 停止 | **不可捕获/忽略**，Ctrl+Z |
| `SIGUSR1` | 10 | 终止 | 用户自定义信号 1 |
| `SIGUSR2` | 12 | 终止 | 用户自定义信号 2 |

---

## 2. sigaction vs signal

### 2.1 为什么不用 signal()

`signal()` 是 POSIX 早期接口，存在可移植性问题和竞争条件。现代代码应使用 `sigaction()`：

```c
// 旧接口（不推荐）
signal(SIGSEGV, my_handler);  // 处理函数仅接受信号编号

// 新接口（推荐）
struct sigaction sa;
memset(&sa, 0, sizeof(sa));
sa.sa_sigaction = my_handler;   // 处理函数接受 sig/siginfo/context
sa.sa_flags     = SA_SIGINFO;   // 启用 siginfo 扩展信息
sigaction(SIGSEGV, &sa, nullptr);
```

### 2.2 sigaction 结构体

```c
struct sigaction {
    union {
        void (*sa_handler)(int);              // 简单处理函数
        void (*sa_sigaction)(int, siginfo_t*, void*);  // 扩展处理函数
    };
    sigset_t   sa_mask;    // 处理函数执行期间要屏蔽的信号集
    int        sa_flags;   // 标志位
    void     (*sa_restorer)(void);  // 已废弃
};
```

**`sa_flags` 常用值：**

| 标志 | 含义 |
|------|------|
| `SA_SIGINFO` | 使用 `sa_sigaction`（三参数版本），可获取错误地址等 |
| `SA_RESTART` | 系统调用被信号中断后自动重启 |
| `SA_NODEFER` | 处理函数执行期间不屏蔽本信号 |
| `SA_RESETHAND` | 处理函数执行一次后恢复默认行为（单次触发） |
| `SA_ONSTACK` | 在 `sigaltstack` 指定的备用栈上运行处理函数 |

### 2.3 siginfo_t 结构

使用 `SA_SIGINFO` 时，处理函数的第二个参数 `siginfo_t` 包含丰富信息：

```c
typedef struct siginfo {
    int      si_signo;   // 信号编号
    int      si_errno;   // 错误码（通常为 0）
    int      si_code;    // 信号来源代码（见下表）
    pid_t    si_pid;     // 发送信号的进程 PID
    uid_t    si_uid;     // 发送信号的进程 UID
    void    *si_addr;    // 导致错误的内存地址（SIGSEGV/SIGBUS/SIGILL）
    int      si_status;  // 子进程退出状态（SIGCHLD）
    long     si_value;   // 实时信号的附加值
    // ...
} siginfo_t;
```

---

## 3. async-signal-safe 函数

### 3.1 核心约束

信号处理函数可能在**任意时刻**中断程序执行，包括正在执行 `malloc` 或持有锁的时刻。因此，信号处理函数中只能调用 **async-signal-safe**（异步信号安全）的函数。

```
⚠️ 危险：信号处理函数中调用 printf()

主程序执行 printf()：
  1. 调用 malloc() 分配缓冲区
  2. 获取 stdout 的锁
  3. 写入缓冲区
                    ← 此时 SIGSEGV 到来，跳转到 handler
                    ← handler 调用 printf()
                    ← 再次尝试获取 stdout 的锁
                    ← 死锁！（主程序持锁，handler 等锁）
```

### 3.2 安全的替代方案

本实现的正确做法：

```cpp
static void segfault_handler(int sig, siginfo_t* info, void* /*ctx*/) {
    char buf[256];
    // snprintf 是 async-signal-safe 的
    int n = snprintf(buf, sizeof(buf),
        "SIGSEGV caught! Fault address: %p  (signal %d)\n",
        info->si_addr, sig);
    write(2, buf, n);   // write() 是 async-signal-safe 的
    // printf(...)      ← 错误！不安全！
    _exit(1);           // _exit() 而非 exit()（后者会刷缓冲区，不安全）
}
```

### 3.3 async-signal-safe 函数（POSIX 认证列表部分）

安全：`write`、`read`、`_exit`、`kill`、`getpid`、`sigaction`、`sigprocmask`、`open`、`close`、`snprintf`（部分实现）

**不安全**：`printf`、`malloc`、`free`、`exit`（会调用 atexit 和刷缓冲区）、`syslog`、`pthread_mutex_lock`、C++ 的 `new`/`delete`

---

## 4. 进程生命周期：fork/exec/wait

### 4.1 fork：复制进程

```cpp
pid_t pid = fork();
if (pid < 0) {
    perror("fork");       // 失败
} else if (pid == 0) {
    // 子进程（返回值 = 0）
    // 获得父进程的完整内存副本（写时复制 COW）
    printf("Child PID: %d\n", getpid());
} else {
    // 父进程（返回值 = 子进程 PID）
    printf("Created child: %d\n", pid);
}
```

**写时复制（Copy-on-Write）：**
- `fork()` 后，父子进程**共享**相同的物理页（只有虚拟地址空间被复制）
- 任何一方**修改**内存时，才会触发页面复制
- 如果子进程立即 `exec`，则完全不需要复制任何页面

```
fork() 后的内存状态：

父进程页表:              子进程页表:
  VA_A → 物理页 P1 (只读)  VA_A → 物理页 P1 (只读)  ← 共享！
  VA_B → 物理页 P2 (只读)  VA_B → 物理页 P2 (只读)  ← 共享！

子进程修改 VA_A：
  内核复制物理页 P1 → 新物理页 P1'
  子进程页表: VA_A → 物理页 P1' (可写)  ← 独占副本
  父进程页表: VA_A → 物理页 P1  (可写)  ← 未受影响
```

### 4.2 exec：替换程序映像

```cpp
// exec 系列函数：用新程序完全替换当前进程
execlp("ls", "ls", "-la", "/tmp", nullptr);
// execlp: 在 PATH 中搜索 "ls"
// exec 成功后，当前代码不再执行！
// 只有失败时才会继续执行下一行
perror("exec");
_exit(1);
```

**exec 之后什么变了/没变：**

| 属性 | exec 后 |
|------|---------|
| 代码段、数据段、堆栈 | 完全替换（新程序） |
| PID | 不变 |
| 文件描述符 | 保留（除非设置了 `FD_CLOEXEC`） |
| 信号处理 | `SIG_IGN` 保留，自定义 handler 重置为默认 |
| 环境变量 | 通过 `execve` 显式传递 |

### 4.3 wait：等待子进程

```cpp
int status;
pid_t waited = waitpid(pid, &status, 0);  // 阻塞等待特定子进程
// 或：pid_t waited = wait(&status);  // 等待任意子进程

if (WIFEXITED(status)) {
    printf("子进程正常退出，退出码: %d\n", WEXITSTATUS(status));
} else if (WIFSIGNALED(status)) {
    printf("子进程被信号 %d 杀死\n", WTERMSIG(status));
}
```

**僵尸进程（Zombie）：**子进程退出后，其 PCB（进程控制块）一直保留在内核，直到父进程调用 `wait`。若父进程不调用 `wait`，子进程成为僵尸进程，占用 PID 和少量内存。

---

## 5. 进程与信号的完整流程

```mermaid
sequenceDiagram
    participant Parent as 父进程
    participant Kernel as 内核
    participant Child as 子进程

    Parent->>Kernel: fork()
    Kernel->>Child: 创建子进程（COW 复制地址空间）
    Kernel-->>Parent: 返回 child_pid
    Kernel-->>Child: 返回 0

    Child->>Kernel: execlp("ls", ...)
    Kernel->>Child: 加载 ls 的程序映像
    Note over Child: ls 执行，输出 /tmp 内容

    Child->>Kernel: exit(0)
    Kernel->>Parent: 发送 SIGCHLD（若有处理函数）
    Note over Child: 变为僵尸进程，等待 wait()

    Parent->>Kernel: waitpid(child_pid, &status, 0)
    Kernel-->>Parent: 返回 child_pid，status 填入退出信息
    Note over Child: 进程完全销毁

    Parent->>Parent: sigaction(SIGSEGV, &sa, nullptr)
    Parent->>Parent: *null_ptr 触发 SIGSEGV
    Kernel->>Parent: 调用 segfault_handler(sig, info, ctx)
    Note over Parent: 打印错误地址，调用 _exit(1)
```

---

## 6. 信号屏蔽（sigprocmask）

在某些临界区，可以暂时屏蔽信号防止中断：

```cpp
sigset_t set, old_set;
sigemptyset(&set);
sigaddset(&set, SIGINT);     // 将 SIGINT 加入屏蔽集
sigaddset(&set, SIGTERM);

// 屏蔽信号（信号到来时进入 pending 队列而非立即处理）
sigprocmask(SIG_BLOCK, &set, &old_set);

// 临界区代码
do_critical_work();

// 恢复原来的信号掩码（解除屏蔽）
sigprocmask(SIG_SETMASK, &old_set, nullptr);
// 被阻塞期间积累的信号此时被递送
```

**sigprocmask 操作类型：**

| 操作 | 含义 |
|------|------|
| `SIG_BLOCK` | 将 set 中的信号加入当前屏蔽集 |
| `SIG_UNBLOCK` | 从当前屏蔽集移除 set 中的信号 |
| `SIG_SETMASK` | 用 set 替换整个屏蔽集 |

---

## 7. SIGSEGV 的实际应用场景

### 7.1 实现边界检查

```cpp
// 用 SIGSEGV 实现访问越界检测
// 在数组末尾后放一个不可访问的 guard page
char* buf = (char*)mmap(NULL, (N+1)*PAGE_SIZE, PROT_READ|PROT_WRITE,
                         MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
mprotect(buf + N*PAGE_SIZE, PAGE_SIZE, PROT_NONE);  // guard page
// 若访问越界，触发 SIGSEGV，handler 可以报告具体位置
```

### 7.2 实现写时复制

```cpp
// mprotect 将页面设为只读，写入时触发 SIGSEGV
// SIGSEGV handler 检测到是 COW 页，复制页面并改为可写
// 这正是内核在 fork() 后的实现原理
```

### 7.3 垃圾收集中的 read barrier

GC（如 Java HotSpot）用 `SIGSEGV` 实现 read barrier：将待扫描对象的页面设为不可访问，当应用代码访问时触发 SIGSEGV，GC 趁机处理该对象。

---

## 8. 实时信号（Real-time Signals）

Linux 的 `SIGRTMIN`（34）到 `SIGRTMAX`（64）是实时信号，与标准信号的区别：

| 特性 | 标准信号 | 实时信号 |
|------|---------|---------|
| 排队 | 同一信号只保留一个 | 支持多个排队 |
| 顺序 | 不保证 | 按发送顺序递送 |
| 附加值 | 无 | 可携带整数/指针 |
| 编号 | 固定含义（SIGTERM=15） | 用户自定义语义 |

```cpp
// 发送实时信号（带附加值）
union sigval val;
val.sival_int = 42;
sigqueue(target_pid, SIGRTMIN+1, val);

// 接收
void rt_handler(int sig, siginfo_t* info, void*) {
    printf("收到实时信号 %d，值 = %d\n", sig, info->si_value.sival_int);
}
```

---

## 9. fork 与信号的继承规则

| 属性 | fork 后子进程 | exec 后 |
|------|-------------|---------|
| 自定义 handler | 继承 | 重置为默认 |
| `SIG_IGN` | 继承 | 保留 |
| 信号掩码 | 继承 | 保留 |
| 待处理信号（pending） | **不继承**（子进程从空集开始） | 清空 |

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 信号处理函数只能用 async-signal-safe 函数 | `printf`、`malloc` 等不安全 |
| 用 `write()` 而非 `printf()` 输出 | `write` 是 async-signal-safe 的 |
| 用 `_exit()` 而非 `exit()` | `exit()` 会刷 stdio 缓冲区，不安全 |
| 使用 `sigaction` 而非 `signal` | 更可靠、可移植 |
| `SA_SIGINFO` 获取 `si_addr` | 仅当需要错误地址等额外信息时 |
| SIGKILL/SIGSTOP 不可捕获 | 内核保留的强制控制手段 |
| `waitpid` 避免僵尸进程 | 父进程必须回收子进程的状态 |
| fork 后立即 exec 不复制内存 | COW 使得 fork+exec 很高效 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase03_process_signal/signal_demo
# 预期输出：
# Parent PID: 12345
# Child PID: 12346, Parent: 12345
# (ls /tmp 的输出)
# Parent: child 12346 exited with status 0
# SIGSEGV handler installed.
# Triggering SIGSEGV by dereferencing null...
# SIGSEGV caught! Fault address: (nil)  (signal 11)
```
