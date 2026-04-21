# Phase 05 — 栈展开（Stack Unwinding）

## 概述

本 Phase 使用 `libunwind` 库手动实现调用栈的打印（backtrace），深入理解栈展开（stack unwinding）的两大用途：C++ 异常传播和调试信息获取。核心是理解 DWARF `.eh_frame` 段如何编码每一帧的恢复信息，使得运行时可以无需帧指针链（RBP chain）也能准确展开调用栈。

---

## 1. 栈展开的两种用途

### 1.1 用途一：C++ 异常处理

```cpp
void c() { throw std::runtime_error("error"); }
void b() { c(); }
void a() { b(); }

// throw 触发栈展开：
// 1. 运行时从当前帧（c）开始向上搜索匹配的 catch
// 2. 每经过一帧，调用该帧中的局部变量析构函数（RAII）
// 3. 找到 catch 后，恢复该帧的寄存器状态并跳转
```

### 1.2 用途二：调试信息（backtrace）

```cpp
// 在崩溃处理函数、性能分析器、调试器中捕获调用栈
void print_backtrace() {
    unw_cursor_t cursor;
    unw_context_t uc;
    unw_getcontext(&uc);       // 保存当前寄存器
    unw_init_local(&cursor, &uc);
    while (unw_step(&cursor) > 0) {
        // 获取每一帧的 IP、SP 和函数名
    }
}
```

两种用途都依赖同一套 DWARF 展开信息（`.eh_frame` 段）。

---

## 2. 帧指针链 vs DWARF 展开

### 2.1 传统方法：帧指针链（RBP Chain）

```
编译选项: -fno-omit-frame-pointer（或 -O0 默认包含）

栈布局：
  高地址
  ┌───────────────┐
  │  父帧的 RBP   │ ← 保存的 RBP（帧指针）
  ├───────────────┤ ← RBP 指向这里
  │  局部变量     │
  │  ...          │
  ├───────────────┤ ← RSP（栈顶）
  低地址

遍历：
  RBP → *(RBP) → 上一帧的 RBP → *(上一帧RBP) → ...

优点: 简单，gdb/perf 可以直接遍历
缺点: 每帧多用 1 个寄存器（RBP）和 8 字节栈空间
     -O2 默认 -fomit-frame-pointer 会省掉 RBP
```

### 2.2 现代方法：DWARF CFI（Call Frame Information）

```
编译选项: -g（生成 DWARF 信息）

即使 -O2 省掉了 RBP，.eh_frame 段仍然记录了如何恢复每个寄存器：
  "在地址 0x401234 到 0x401260，RSP = CFA，RBP 在 CFA-16 处，RIP 在 CFA-8 处"

libunwind 读取这些规则，可以精确展开任意优化后的代码。

优点: 无需 RBP，适合高度优化的代码
缺点: .eh_frame 段增加二进制大小；解析较慢
```

---

## 3. libunwind API 详解

### 3.1 核心数据类型

```c
unw_context_t uc;   // 保存完整的机器状态（所有寄存器）
                    // 相当于 getcontext() 的结果

unw_cursor_t cursor; // 展开游标，表示"当前正在查看第几帧"
                     // 通过 unw_step() 向调用者方向移动
```

### 3.2 API 使用流程

```c
// 1. 捕获当前寄存器状态
unw_context_t uc;
unw_getcontext(&uc);

// 2. 初始化游标（从当前帧开始）
unw_cursor_t cursor;
unw_init_local(&cursor, &uc);

// 3. 逐帧展开
while (unw_step(&cursor) > 0) {
    // unw_step 返回 > 0 表示成功移到上一帧
    // 返回 0 表示到达最外层（main 或线程入口）
    // 返回 < 0 表示错误

    // 4. 获取当前帧的寄存器
    unw_word_t ip, sp;
    unw_get_reg(&cursor, UNW_REG_IP, &ip);  // 指令指针
    unw_get_reg(&cursor, UNW_REG_SP, &sp);  // 栈指针

    // 5. 获取函数名和偏移
    char name[256];
    unw_word_t offset;
    unw_get_proc_name(&cursor, name, sizeof(name), &offset);
    // name = "level_b", offset = 当前 IP 距函数起始的字节数

    printf("#%d  %s+0x%lx  ip=0x%lx\n", frame++, name, offset, ip);
}
```

### 3.3 完整示例输出

对于 `level_a() → level_b() → level_c() → print_backtrace()` 调用链：

```
=== Backtrace from level_c ===
  #0   0x00007f...  print_backtrace+0x3c  (sp=0x7ffd...)
  #1   0x00400abc   level_c+0x12          (sp=0x7ffd...)
  #2   0x00400ac8   level_b+0x0e          (sp=0x7ffd...)
  #3   0x00400ad4   level_a+0x0e          (sp=0x7ffd...)
  #4   0x00400ae8   main+0x28             (sp=0x7ffd...)
  #5   0x00007f...  __libc_start_main+0xe7 (sp=0x7ffd...)
```

---

## 4. .eh_frame 段结构

### 4.1 整体布局

`.eh_frame` 是二进制编码的 DWARF 数据，由一系列记录组成：

```
.eh_frame 段：
┌─────────────────────────────────────┐
│  CIE (Common Information Entry)     │ ← 公共信息（代码对齐因子、数据对齐因子、返回地址寄存器）
├─────────────────────────────────────┤
│  FDE (Frame Description Entry)      │ ← 函数 foo 的展开规则
│  FDE (Frame Description Entry)      │ ← 函数 bar 的展开规则
│  FDE (Frame Description Entry)      │ ← ...
│  ...                                │
└─────────────────────────────────────┘
```

### 4.2 CIE（公共信息条目）

```
CIE 内容：
  length           : 4字节，记录长度
  CIE_id           : 0（区别于 FDE）
  version          : 1 或 3
  augmentation     : "zR"（表示有 FDE 地址编码格式）
  code_alignment   : 指令地址的对齐因子（x86-64 = 1）
  data_alignment   : -8（即 CFA 减 8 等于 RA 的位置）
  return_address_column : 16（rip 的 DWARF 编号）
  initial_instructions : 初始 CFI 规则
```

### 4.3 FDE（帧描述条目）

```
FDE 内容：
  length            : 4字节
  CIE_pointer       : 指向对应的 CIE
  pc_begin          : 函数起始地址
  pc_range          : 函数的字节长度
  instructions      : CFI 字节码指令序列
```

### 4.4 CFI 指令示例

编译器为函数生成的 CFI 指令：

```asm
foo:
    # CFI: DW_CFA_def_cfa rsp, 8
    # 含义：CFA（规范帧地址）= RSP + 8（函数入口时 RSP 指向 ret 地址下方）

    push rbp
    # CFI: DW_CFA_advance_loc 1（前进 1 条指令）
    # CFI: DW_CFA_def_cfa_offset 16（CFA = RSP + 16）
    # CFI: DW_CFA_offset rbp, -16（RBP 保存在 CFA - 16 处）

    mov rbp, rsp
    # CFI: DW_CFA_def_cfa_register rbp（CFA 现在用 RBP 计算）

    sub rsp, 32
    # 不需要更新 CFI（CFA 基于 RBP，RSP 变化无影响）

    ...

    leave  # mov rsp,rbp; pop rbp
    ret
    # CFI: DW_CFA_def_cfa rsp, 8（恢复为入口时的规则）
```

---

## 5. -fno-omit-frame-pointer 的影响

### 5.1 性能影响

```
默认 -O2（省略帧指针）：
  + RBP 可作为通用寄存器，减少寄存器压力
  + 某些循环在 x86-64 上可以少一次内存访问
  - 简单的帧指针遍历失效，需要 DWARF 展开

-fno-omit-frame-pointer：
  - RBP 被占用，其他变量多用一个寄存器或溢出到栈
  - 性能影响：通常 1-5%，有时更多
  + perf、gdb、pprof 可以用简单的 RBP 链遍历
  + 用于生产环境的性能分析（如 Google 的所有 C++ 二进制）
```

### 5.2 实际选择

```
场景                              推荐选项
----------------------------------------------------------
生产服务器（性能优先）            -O2（默认省略 RBP）
                                  用 .eh_frame 做 profiling
性能分析/调试构建                  -O2 -fno-omit-frame-pointer
内核代码（CONFIG_FRAME_POINTER）  -fno-omit-frame-pointer
嵌入式（空间受限）                 -fomit-frame-pointer
```

---

## 6. 异步信号安全的栈展开

在信号处理函数中使用 libunwind 需要特别小心：

```cpp
static void crash_handler(int sig, siginfo_t* info, void* ucontext) {
    // ucontext 包含信号触发时的寄存器状态
    // 可以用来初始化 libunwind 游标
    unw_context_t uc;
    // 方式 1: 使用 signal 提供的 ucontext
    // 方式 2: unw_getcontext(&uc) 但这会从 signal handler 自身开始

    // ⚠️ libunwind 内部可能调用 malloc，不是完全 async-signal-safe
    // 生产用途应使用 backtrace()（glibc 的 async-signal-safe 版本）
    // 或预先分配缓冲区

    unw_init_local(&cursor, &uc);
    // ...（展开代码）
}
```

### 6.1 更安全的替代方案

```cpp
#include <execinfo.h>

static void crash_handler(int sig) {
    void* buffer[50];
    int n = backtrace(buffer, 50);    // async-signal-safe（通常）
    backtrace_symbols_fd(buffer, n, STDERR_FILENO);  // 写到 fd，安全
    _exit(1);
}
```

---

## 7. C++ 异常与栈展开的关系

```mermaid
flowchart TD
    A[throw 语句执行] --> B[__cxa_throw 调用]
    B --> C[_Unwind_RaiseException]
    C --> D{当前帧有 catch?}
    D -->|否| E[调用该帧中所有<br/>局部变量的析构函数<br/>RAII 清理]
    E --> F[unwind 到上一帧<br/>使用 .eh_frame 数据]
    F --> D
    D -->|是| G[调用 landing pad<br/>恢复寄存器状态]
    G --> H[执行 catch 块]
    H --> I[继续正常执行]
```

**landing pad**：编译器为每个 `try/catch` 块生成的特殊代码段，在 `.gcc_except_table` 中记录其位置。展开时跳转到 landing pad，然后跳入对应的 catch 块。

---

## 8. 符号解析与 Demangling

C++ 函数名经过 name mangling，需要 demangle 还原可读名称：

```cpp
#include <cxxabi.h>

const char* mangled = "_ZN4mystl6vectorIiENS_9allocatorIiEE9push_backERKi";
int status;
char* demangled = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);
if (status == 0) {
    printf("%s\n", demangled);
    // 输出: mystl::vector<int, mystl::allocator<int>>::push_back(int const&)
    free(demangled);
}
```

完整集成（在 `print_backtrace` 中）：

```cpp
char raw_name[256];
unw_word_t offset;
unw_get_proc_name(&cursor, raw_name, sizeof(raw_name), &offset);

int status;
char* demangled = abi::__cxa_demangle(raw_name, nullptr, nullptr, &status);
const char* display_name = (status == 0) ? demangled : raw_name;
printf("  %s+0x%lx\n", display_name, offset);
if (demangled) free(demangled);
```

---

## 9. addr2line：地址转源码行号

结合 `-g` 编译信息，可以把 IP 地址转换为源文件和行号：

```bash
# 编译时加 -g
g++ -O0 -g backtrace.cpp -lunwind -o backtrace

# 从 backtrace 输出中取一个地址（如 0x00400abc）
addr2line -e ./backtrace -f -C 0x00400abc
# 输出:
# level_c()
# /path/to/backtrace.cpp:35
```

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| `unw_getcontext` 捕获当前状态 | 包括所有通用寄存器 |
| `unw_step` 返回 0 表示到最外层 | 不是错误，是正常终止 |
| `.eh_frame` 段必须存在 | 需要 `-g` 或至少不剥离 `.eh_frame` |
| `UNW_LOCAL_ONLY` 宏 | 只展开本进程，比跨进程版本更快 |
| 信号处理中慎用 libunwind | 可能内部调用 malloc，非完全 async-signal-safe |
| demangling 需要 `<cxxabi.h>` | 否则只能看到 mangled 名称 |
| `-rdynamic` 链接选项 | 导出动态符号表，使 `unw_get_proc_name` 可查到函数名 |
| `offset` 是函数内偏移 | 结合 `addr2line` 可定位到源码行 |

---

## 构建与运行

```bash
# 需要安装 libunwind 开发包
sudo apt install libunwind-dev

cmake -B build && cmake --build build -j$(nproc)
./build/phase05_stack_unwind/backtrace

# 或直接编译
g++ -O0 -g phase05_stack_unwind/backtrace.cpp -lunwind -o backtrace_demo
./backtrace_demo
```
