# C++ 内功修炼 — 完整课程

> 写 C++ 时，脑中能同步运行汇编视角、内存视角、硬件视角。

---

## 项目简介

本课程是一套系统化的 C++ 底层原理修炼路径，覆盖从汇编指令到 JIT 编译器的完整知识链。每个模块都包含可运行的代码示例、Google Test 验证和动手实验，帮助你建立对 C++ 程序运行机制的深层认知。

课程以"可观测"为核心理念：每一个知识点都通过 `objdump`、`perf`、`gdb` 等工具直接验证，不依赖黑盒假设。

**适合人群：**
- 有 C++ 基础，想深入理解底层机制的工程师
- 想写出高性能代码的系统程序员
- 准备系统编程面试的候选人

---

## 总体架构

```mermaid
graph TD
    M01["模块一: 汇编基础\n寄存器/调用约定/C++→汇编/inline asm/libc"]
    M02["模块二: C++ 代价模型\n传参/vtable/模板/异常/移动语义/atomic"]
    M03["模块三: 内存与缓存\n缓存延迟/局部性/AoS-SoA/false sharing/对齐/分支/预取"]
    M04["模块四: SIMD\nSSE2/AVX2/自动向量化/intrinsic/矩阵乘法/图像处理"]
    M05["模块五: 编译链接器\n编译流水线/ELF/GOT-PLT/优化pass/LTO-PGO/DWARF"]
    M06["模块六: OS 接口\nsyscall/mmap分配器/信号/futex/栈展开/LD_PRELOAD"]
    M07["模块七: JIT\nmmap执行/x86编码/表达式JIT/寄存器分配/Mini JIT"]

    M01 --> M02
    M01 --> M03
    M02 --> M04
    M03 --> M04
    M01 --> M05
    M05 --> M06
    M05 --> M07
    M04 --> M07
```

---

## 前置知识

| 知识领域 | 最低要求 | 推荐程度 |
|---------|---------|---------|
| C++ 语言 | 熟悉类、指针、引用、模板基础 | 必须 |
| 操作系统 | 了解进程、内存、文件的基本概念 | 必须 |
| 计算机组成 | 知道 CPU、内存、缓存的存在 | 必须 |
| 汇编语言 | 无要求（模块一从零开始）| 无需 |
| Linux 命令行 | 会用 bash、gcc、make | 必须 |
| 数学 | 二进制、十六进制运算 | 必须 |

---

## 硬件要求

| 模块 | 硬件要求 | 说明 |
|------|---------|------|
| 01–03, 05–07 | 任意 x86-64 CPU | 无特殊要求 |
| 04 SIMD | **支持 AVX2 的 CPU** | Intel Haswell (2013) / AMD Ryzen (2017) 以上 |

检查 AVX2 支持：
```bash
grep -m1 avx2 /proc/cpuinfo && echo "AVX2 supported" || echo "AVX2 NOT supported"
```

---

## 工具链安装

```bash
sudo apt update
sudo apt install -y \
    g++-10 gcc-10 \
    cmake make \
    gdb \
    linux-tools-generic linux-tools-$(uname -r) \
    valgrind \
    pahole \
    libunwind-dev \
    binutils \
    strace \
    ltrace
```

> 系统默认编译器为 GCC 7，不支持 C++17。本项目所有模块均需使用 `CXX=g++-10 CC=gcc-10`。

---

## 快速开始

### 构建所有模块

```bash
cd /home/aoi/AWorkSpace/cpp_internals
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
```

### 运行所有测试

```bash
cd build
ctest --output-on-failure
```

### 构建单个模块

```bash
# 只构建 module01 的 phase01
cmake --build build --target phase01_test

# 只构建 module01 的 phase02
cmake --build build --target phase02_test
```

### Debug 模式构建（汇编更直观，无优化）

```bash
CXX=g++-10 CC=gcc-10 cmake -B build_debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build_debug -j$(nproc)
```

---

## 模块详细说明

### 模块 01 — 汇编基础（5 phases）

**目标**：建立 x86-64 汇编的直觉，能读懂编译器输出，理解 C++ 代码在 CPU 层面的运行方式。

| Phase | 目录 | 内容 |
|-------|------|------|
| 01 | `phase01_registers/` | 16 个通用寄存器、RFLAGS、寻址模式、Intel vs AT&T 语法 |
| 02 | `phase02_calling_convention/` | System V AMD64 ABI、参数传递顺序、栈帧布局、caller/callee-saved |
| 03 | `phase03_cpp_to_asm/` | if/else→cmp+jcc、循环→inc+cmp+jl、switch→跳转表、struct→字段偏移、vtable 间接调用 |
| 04 | `phase04_inline_asm/` | GCC inline asm 语法、rdtsc、cpuid、lock cmpxchg、bsf/bsr/popcnt、memory barrier |
| 05 | `phase05_libc_hotpaths/` | 手写汇编实现 strlen/memcpy/memset/strcmp，SIMD 加速与基准测试 |

---

### 模块 02 — C++ 代价模型（6 phases）

**目标**：量化 C++ 各种语言特性的实际代价，做到"写代码时脑中有汇编"。

| Phase | 内容 |
|-------|------|
| 01 | 值传递 vs 引用传递 vs 移动语义的汇编差异 |
| 02 | vtable 机制：对象布局、虚函数调用链、多继承 vtable |
| 03 | 模板实例化与代码膨胀，constexpr 求值 |
| 04 | 异常处理：DWARF 展开表、零代价异常路径 |
| 05 | 移动语义：移动构造、完美转发的汇编代价 |
| 06 | std::atomic：内存序、lock-free 数据结构基础 |

---

### 模块 03 — 内存与缓存（7 phases）

**目标**：理解内存层级延迟，写出缓存友好的代码，用 perf 验证性能差异。

| Phase | 内容 |
|-------|------|
| 01 | 缓存延迟测量：L1/L2/L3/RAM 延迟数字 |
| 02 | 空间局部性：顺序访问 vs 随机访问 |
| 03 | 时间局部性：矩阵转置、循环重排 |
| 04 | AoS vs SoA：结构体数组 vs 数组结构体 |
| 05 | False sharing：多线程伪共享、padding 修复 |
| 06 | 内存对齐：aligned_alloc、SSE 对齐要求 |
| 07 | 硬件预取与软件预取 `__builtin_prefetch` |

---

### 模块 04 — SIMD（6 phases）

**目标**：使用 SSE2/AVX2 intrinsics 写向量化代码，理解自动向量化的条件。

> **注意**：需要 AVX2 支持的 CPU（Intel Haswell 2013+ 或 AMD Ryzen 2017+）。

| Phase | 内容 |
|-------|------|
| 01 | SSE2 基础：128-bit 寄存器、packed/scalar 操作 |
| 02 | AVX2：256-bit 寄存器、256-bit 整数/浮点 |
| 03 | 自动向量化：触发条件、`-fopt-info-vec`、对齐提示 |
| 04 | Intrinsic 实战：手动向量化 dot product、filter |
| 05 | 矩阵乘法：分块 + SIMD 优化 |
| 06 | 图像处理：RGBA 通道分离、亮度调整 |

---

### 模块 05 — 编译与链接器（6 phases）

**目标**：理解从源码到可执行文件的完整流程，能解读 ELF 文件、调试链接问题。

| Phase | 内容 |
|-------|------|
| 01 | 编译流水线：预处理→编译→汇编→链接 |
| 02 | ELF 文件结构：sections、segments、符号表 |
| 03 | GOT/PLT：动态链接、延迟绑定 |
| 04 | 优化 pass：内联、常量折叠、循环展开 |
| 05 | LTO 与 PGO：链接期优化、基于 profile 的优化 |
| 06 | DWARF：调试信息格式，gdb 工作原理 |

---

### 模块 06 — OS 接口（6 phases）

**目标**：理解程序与操作系统的交互，手写内存分配器和用户态互斥锁。

| Phase | 内容 |
|-------|------|
| 01 | syscall：`write`/`read`/`exit` 的汇编实现 |
| 02 | mmap 分配器：手写 `malloc`/`free` |
| 03 | 信号处理：`sigaction`、信号安全函数 |
| 04 | futex：用户态快速互斥锁实现 |
| 05 | 栈展开：`unwind`、`backtrace`、C++ 异常基础设施 |
| 06 | LD_PRELOAD：拦截 libc 函数、内存检测工具原理 |

---

### 模块 07 — JIT 编译器（5 phases）

**目标**：从零实现一个能将表达式编译为 x86 机器码并执行的 Mini JIT。

| Phase | 内容 |
|-------|------|
| 01 | mmap 可执行内存：`PROT_EXEC` 页面、函数指针调用 |
| 02 | x86-64 指令编码：REX 前缀、ModRM、立即数编码 |
| 03 | 表达式 JIT：将 AST 编译为 x86 机器码 |
| 04 | 寄存器分配：线性扫描分配、溢出处理 |
| 05 | Mini JIT 编译器：完整实现 + 性能基准 |

---

## 学习路线

```mermaid
graph LR
    START(["开始"]) --> A["模块01\n汇编基础\n2周"]
    A --> B["模块02\nC++代价\n2周"]
    A --> C["模块03\n缓存\n1周"]
    B --> D["模块04\nSIMD\n2周"]
    C --> D
    B --> E["模块05\n编译链接\n2周"]
    E --> F["模块06\nOS接口\n2周"]
    D --> G["模块07\nJIT\n3周"]
    F --> G
    G --> END(["内功大成"])
```

**推荐阅读顺序：**

1. **主线路径**（14 周）：M01 → M02 → M03 → M04 → M05 → M06 → M07
2. **速成路径**（6 周）：M01 → M02 → M05（理解底层原理后直接跳 JIT 准备）
3. **性能优化路径**（5 周）：M01 → M03 → M04（专注高性能计算）
4. **系统编程路径**（6 周）：M01 → M05 → M06（专注 OS 接口和工具）

---

## 工具使用指南

### objdump — 反汇编利器

```bash
# 反汇编整个可执行文件（Intel 语法）
objdump -d -M intel ./a.out

# 只看某个函数的汇编
objdump -d -M intel ./a.out | grep -A 30 "<function_name>"

# 查看 ELF sections
objdump -h ./a.out

# 查看符号表
objdump -t ./a.out | c++filt

# 查看重定位表（了解 GOT/PLT）
objdump -R ./a.out

# 同时显示源码和汇编（需要 Debug 信息）
objdump -d -M intel -S ./a.out
```

### perf — 性能分析

```bash
# 基本统计：指令数、缓存命中率、分支预测
perf stat ./a.out

# 详细缓存统计
perf stat -e \
    cache-references,cache-misses,\
    L1-dcache-loads,L1-dcache-load-misses,\
    LLC-loads,LLC-load-misses \
    ./a.out

# 分支预测统计
perf stat -e branch-instructions,branch-misses ./a.out

# 采样式 profiling（找热点函数）
perf record -g ./a.out
perf report

# 实时监控（每秒刷新）
perf top

# 查看汇编级热点（需要 Debug 信息）
perf record -e cycles:u -g ./a.out
perf annotate
```

### valgrind — 内存检测

```bash
# 内存泄漏检测
valgrind --leak-check=full ./a.out

# 缓存模拟（cachegrind）
valgrind --tool=cachegrind ./a.out
cg_annotate cachegrind.out.*

# 堆内存分析（massif）
valgrind --tool=massif ./a.out
ms_print massif.out.*

# 调用图分析（callgrind）
valgrind --tool=callgrind ./a.out
callgrind_annotate callgrind.out.*
```

### gdb — 调试器（汇编级）

```bash
# 启动 gdb
gdb ./a.out

# 常用命令：
# (gdb) layout asm          — 显示汇编视图
# (gdb) layout regs         — 显示寄存器视图
# (gdb) layout split        — 同时显示源码和汇编
# (gdb) break *0x401234     — 在地址处设断点
# (gdb) break function_name — 在函数入口设断点
# (gdb) si                  — 单步执行（汇编指令级）
# (gdb) ni                  — 单步执行（不进入函数）
# (gdb) x/10i $rip          — 查看当前指令后的10条指令
# (gdb) info registers      — 查看所有寄存器
# (gdb) p $rax              — 查看寄存器值
# (gdb) x/8xg $rsp          — 查看栈内容（8个8字节十六进制）
# (gdb) disassemble func    — 反汇编函数

# TUI 模式（文本 UI，推荐）
gdb -tui ./a.out
```

### readelf — ELF 解析

```bash
# 查看所有 sections
readelf -S ./a.out

# 查看 segments（程序头）
readelf -l ./a.out

# 查看符号表
readelf -s ./a.out | c++filt

# 查看动态链接信息
readelf -d ./a.out

# 查看重定位表
readelf -r ./a.out

# 查看 DWARF 调试信息
readelf --debug-dump=info ./a.out | head -100
```

### strace — 系统调用追踪

```bash
# 追踪所有系统调用
strace ./a.out

# 只追踪特定系统调用
strace -e trace=mmap,brk,write ./a.out

# 统计系统调用次数和时间
strace -c ./a.out

# 追踪子进程
strace -f ./a.out

# 输出到文件
strace -o strace.log ./a.out
```

### 生成汇编文件（最常用）

```bash
# 生成 Intel 语法汇编（-O2 优化）
g++-10 -O2 -S -masm=intel foo.cpp -o foo.s

# 不优化（更直观，适合学习）
g++-10 -O0 -S -masm=intel foo.cpp -o foo.s

# 在线工具：https://godbolt.org（推荐，可实时对比不同优化级别）

# 查看结构体内存布局
g++-10 -g -c foo.cpp && pahole foo.o

# 查看编译器向量化信息
g++-10 -O2 -mavx2 -fopt-info-vec foo.cpp -o foo
```

---

## 模块概览表

| 模块 | Phase 数 | 核心知识点 | 主要产出 | 参考时间 |
|------|---------|-----------|---------|---------|
| 01 汇编基础 | 5 | 寄存器、ABI、C++↔汇编、inline asm | 汇编文件 + Google Test | 2 周 |
| 02 C++ 代价 | 6 | 传参代价、vtable、异常、移动语义 | benchmark + 汇编验证 | 2 周 |
| 03 内存缓存 | 7 | cache 层级、局部性、MESI、预取 | 性能数字对比 | 1 周 |
| 04 SIMD | 6 | SSE2/AVX2、自动向量化、矩阵乘法 | 向量化代码 | 2 周 |
| 05 编译链接 | 6 | ELF、GOT/PLT、优化 pass、DWARF | ELF parser | 2 周 |
| 06 OS 接口 | 6 | syscall、mmap 分配器、futex、LD_PRELOAD | 手写分配器/mutex | 2 周 |
| 07 JIT | 5 | x86 编码、表达式 JIT、寄存器分配 | Mini JIT 编译器 | 3 周 |

---

## 每日修炼建议

1. **写完 C++ 先脑中走一遍汇编** → 再用 `godbolt.org` 验证
2. **每个数据结构问自己**：内存布局是什么？访问一个字段几条指令？
3. **写 benchmark 前先预测结果** → 结果出来后解释差异
4. **`objdump -d -M intel` 是你最好的朋友**
5. **看到奇怪的性能现象**：先用 `perf stat` 看缓存命中率，再用 `perf record` 找热点

---

## 推荐参考资料

- [Intel® 64 and IA-32 Architectures Software Developer's Manual](https://software.intel.com/content/www/us/en/develop/articles/intel-sdm.html) — x86 指令集权威文档
- [System V Application Binary Interface AMD64](https://refspecs.linuxbase.org/elf/x86_64-abi-0.99.pdf) — Linux x86-64 ABI 规范
- [Agner Fog's optimization manuals](https://www.agner.org/optimize/) — CPU 微架构优化指南（必读）
- [godbolt.org](https://godbolt.org) — 在线编译器，实时查看汇编
- *Computer Systems: A Programmer's Perspective* (Bryant & O'Hallaron) — CS:APP，经典教材
- *What Every Programmer Should Know About Memory* (Ulrich Drepper) — 内存系统深度解析
