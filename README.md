# C++ 内功修炼 — 完整课程

> 写 C++ 时，脑中能同步运行汇编视角、内存视角、硬件视角。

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

## 快速开始

```bash
# 构建所有模块
cd /home/aoi/AWorkSpace/cpp_internals
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# 运行所有测试
cd build && ctest --output-on-failure

# 只构建单个模块
cmake --build build --target phase01_test  # module01 phase01
```

## 工具链安装

```bash
sudo apt update
sudo apt install -y \
    g++-10 gcc-10 \
    cmake make \
    gdb \
    perf linux-tools-generic \
    valgrind \
    pahole \
    libunwind-dev \
    binutils \
    objdump \
    strace \
    ltrace
```

## 模块概览

| 模块 | Phase 数 | 核心知识点 | 产出 |
|------|---------|-----------|------|
| 01 汇编基础 | 5 | 寄存器、ABI、C++↔汇编、inline asm | 汇编文件 + Google Test |
| 02 C++ 代价 | 6 | 传参代价、vtable、异常、移动语义 | benchmark + 汇编验证 |
| 03 内存缓存 | 7 | cache 层级、局部性、MESI、预取 | 性能数字对比 |
| 04 SIMD | 6 | SSE2/AVX2、自动向量化、矩阵乘法 | 向量化代码 |
| 05 编译链接 | 6 | ELF、GOT/PLT、优化 pass、DWARF | ELF parser |
| 06 OS 接口 | 6 | syscall、mmap 分配器、futex、LD_PRELOAD | 手写分配器/mutex |
| 07 JIT | 5 | x86 编码、表达式 JIT、寄存器分配 | Mini JIT 编译器 |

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

## 每日修炼建议

1. **写完 C++ 先脑中走一遍汇编** → 再用 `godbolt.org` 验证
2. **每个数据结构问自己**：内存布局是什么？访问一个字段几条指令？
3. **写 benchmark 前先预测结果** → 结果出来后解释差异
4. **`objdump -d -M intel` 是你最好的朋友**

## 日常工具命令

```bash
# 查看汇编（最常用）
g++ -O2 -S -masm=intel foo.cpp -o foo.s
# 或在线: https://godbolt.org

# 性能分析
perf stat ./a.out
perf stat -e cache-misses,cache-references,L1-dcache-load-misses ./a.out

# 查看结构体布局
g++ -g -c foo.cpp && pahole foo.o

# 查看 ELF sections
objdump -h a.out
readelf -S a.out
nm a.out | c++filt | sort

# 追踪系统调用
strace ./a.out

# 调试汇编
gdb -tui a.out
# (gdb) layout asm
# (gdb) layout regs
```
