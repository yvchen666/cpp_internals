# Phase 01 — 编译流水线（更新版）

## 一、从源码到可执行文件：完整流程

```mermaid
flowchart LR
    SRC[".cpp 源文件"] -->|"cpp 预处理器"| PP[".i 预处理文件\n展开宏/头文件"]
    PP -->|"cc1 编译器前端"| ASM[".s 汇编文件\nC++→汇编"]
    ASM -->|"as 汇编器"| OBJ[".o 目标文件\nELF relocatable"]
    OBJ -->|"ld 链接器"| EXE["可执行文件\nELF executable"]
    LIBS[".a 静态库\n.so 动态库"] --> EXE
```

编译器实际是多个工具的集成，`g++ file.cpp` 会自动调用以下工具链：

```
g++ example.cpp
  ↓
cpp → cc1 → as → collect2(ld)
 预处理  编译  汇编     链接
```

---

## 二、各阶段详解

### 阶段 1：预处理（Preprocessing）

**工具**：`cpp`（C PreProcessor）
**输入**：`.cpp` 文件
**输出**：`.i` 文件（纯 C++ 文本，不含预处理指令）

预处理做3件事：

```bash
# 1. 宏展开
#define MAX(a,b) ((a)>(b)?(a):(b))
int x = MAX(3,7);   →   int x = ((3)>(7)?(3):(7));

# 2. 头文件包含（递归）
#include <cstdio>   →   插入整个 /usr/include/stdio.h 的内容
                         通常展开到 10,000+ 行！

# 3. 条件编译
#ifdef DEBUG
    printf("debug info");  // DEBUG 未定义 → 整个块被删除
#endif

# 查看预处理结果
g++ -E example.cpp -o example.i
wc -l example.i          # 通常 5000-15000 行
g++ -E example.cpp | grep -v "^#"  # 过滤行号注释
```

**关键观察**：`#include <vector>` 一行会展开成数千行模板代码 — 这是 C++ 编译慢的主要原因之一（因此有预编译头文件、modules 等优化手段）。

---

### 阶段 2：编译（Compilation）

**工具**：`cc1`（GCC 前端）/ `clang`
**输入**：`.i` 文件
**输出**：`.s` 汇编文件

这是**最复杂**的阶段，包含多个子阶段：

```mermaid
flowchart LR
    I[".i 文件"] --> LEX["词法分析\n(Lexer)\nC++代码→Token流"]
    LEX --> PARSE["语法分析\n(Parser)\nToken流→AST"]
    PARSE --> SEM["语义分析\n类型检查\n模板实例化"]
    SEM --> IR["中间表示\n(IR)\nGCC:GIMPLE\nLLVM:IR"]
    IR --> OPT["优化Pass\n常量折叠/内联/\n循环优化/SIMD"]
    OPT --> CODEGEN["代码生成\n指令选择\n寄存器分配\n指令调度"]
    CODEGEN --> ASM[".s 汇编文件"]
```

```bash
# 不同优化级别的汇编对比
g++ -O0 -S -masm=intel example.cpp -o example_O0.s
g++ -O2 -S -masm=intel example.cpp -o example_O2.s
g++ -O3 -S -masm=intel example.cpp -o example_O3.s
wc -l example_O0.s example_O2.s  # O2 通常更短（内联后死码被消除）
```

#### GCC GIMPLE vs LLVM IR

**GCC GIMPLE**（内部使用，不对外暴露）：
```
# GCC 内部的中间表示（三地址码）
# a + b + c 的 GIMPLE 形式：
  t1 = a + b;
  t2 = t1 + c;
  return t2;
```

**LLVM IR**（可直接查看）：
```bash
clang -O2 -emit-llvm -S example.cpp -o example.ll
cat example.ll

# LLVM IR 示例（example.cpp 的 cube 函数）：
define i32 @_Z4cubei(i32 %x) {
  %mul = mul nsw i32 %x, %x
  %mul1 = mul nsw i32 %mul, %x
  ret i32 %mul1
}
```

LLVM IR 是 SSA（静态单赋值）形式：每个变量只被赋值一次。

---

### 阶段 3：汇编（Assembly）

**工具**：`as`（GNU Assembler）
**输入**：`.s` 汇编文件
**输出**：`.o` ELF 目标文件（可重定位）

```bash
g++ -c example.s -o example.o    # 或
g++ -c example.cpp -o example.o  # 直接从 .cpp 生成 .o

# 查看 .o 的内容
objdump -d -M intel example.o    # 反汇编
readelf -S example.o             # 查看节区
nm example.o                     # 查看符号
```

`.o` 文件的特点：
- 代码地址从 0 开始（可重定位）
- 外部符号（如 printf）地址未填写（`.rela.text` 记录需要重定位的位置）
- 包含符号表（`.symtab`）和字符串表（`.strtab`）

---

### 阶段 4：链接（Linking）

**工具**：`ld`（GNU Linker），通过 `collect2` 调用
**输入**：多个 `.o` 文件 + `.a`/`.so` 库
**输出**：可执行文件或共享库

```bash
g++ example.o -o example         # 链接，自动添加 C++ 运行时
g++ -v example.o -o example      # -v 打印完整 ld 命令

# 链接器做的事：
# 1. 符号解析：将所有未解析的外部符号（printf、_Unwind_Resume等）找到定义
# 2. 重定位：根据 .rela.text 填写正确的地址
# 3. 节区合并：所有 .o 的 .text 合并为一个 .text
# 4. 生成程序头（PT_LOAD）供操作系统加载
```

---

## 三、`-save-temps`：保留所有中间产物

```bash
# example.cpp 中的代码（带宏/模板/内联函数）
g++ -save-temps -masm=intel example.cpp -o example

# 生成以下文件：
# example.i    ← 预处理后（纯文本）
# example.s    ← 汇编文件（可读汇编）
# example.o    ← 目标文件（二进制）
# example      ← 最终可执行文件

# 对比宏展开前后：
echo "MAX(3+x, y*2)" | g++ -E -x c++ -
# 输出: ((3+x) > (y*2) ? (3+x) : (y*2))
```

---

## 四、ELF 目标文件的 Section 结构

```bash
objdump -h example.o

# 关键节区：
Section  作用
.text    机器码（函数体、代码）
.data    已初始化的全局/静态变量（有初始值，占文件空间）
.bss     未初始化的全局/静态变量（无初始值，不占文件空间，运行时清零）
.rodata  只读数据（字符串常量、const 全局变量）
.symtab  符号表（函数名、变量名 → 地址）
.strtab  字符串表（.symtab 中名字的实际字符串）
.rela.text 重定位表（记录哪些地方需要链接时填写地址）
.eh_frame  异常处理帧信息（C++ 异常/stack unwinding）
```

### example.cpp 中的变量分布

```cpp
int global_var = 42;            // → .data（已初始化，值 42 存在文件中）
const char* global_str = "..."; // 指针 → .data，字符串 → .rodata
// 未初始化的全局变量 int x;   // → .bss（不占文件空间）
// 局部变量（栈上）             // → 不在任何节区，运行时使用 rsp/rbp
```

---

## 五、优化级别对比

| 优化级别 | 启用的优化 | 适用场景 |
|---------|---------|---------|
| `-O0` | 无优化，每条语句对应汇编 | 调试 |
| `-O1` | 基本：常量折叠/死码消除/内联（小函数） | 快速构建 |
| `-O2` | O1+ 循环优化/CSE/别名分析 | **发布版推荐** |
| `-O3` | O2+ 向量化/激进内联/循环展开 | 计算密集型 |
| `-Os` | O2 但最小化代码大小 | 嵌入式/固件 |
| `-Og` | 调试友好优化（GDB可用）| 开发调试 |

```bash
# 对比 O0 和 O2 的 cube 函数汇编：
g++ -O0 -S -masm=intel example.cpp -o /dev/stdout 2>/dev/null | grep -A 10 "_Z4cubei"
# O0: 3次乘法 + 栈帧 + 多次 mov

g++ -O2 -S -masm=intel example.cpp -o /dev/stdout 2>/dev/null | grep -A 5 "_Z4cubei"
# O2: imul edi,edi / imul eax,edi,eax / ret  (3条指令)
```

---

## 六、实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase01_pipeline

# 查看 example.cpp 的各阶段产物
g++ -save-temps -masm=intel example.cpp -o example

# 验证宏展开：
grep "MAX\|SQUARE" example.i | head -5   # 应该看不到宏名，只有展开结果

# 验证内联：
grep "cube" example.s   # O0: 应看到 call _Z4cubei；O2: 直接内联，看不到 call

# 对比优化级别的汇编大小：
g++ -O0 -S example.cpp -o O0.s && wc -l O0.s
g++ -O2 -S example.cpp -o O2.s && wc -l O2.s
g++ -O3 -S example.cpp -o O3.s && wc -l O3.s
```
