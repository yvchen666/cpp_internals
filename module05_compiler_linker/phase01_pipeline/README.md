# Phase 01 — 编译流水线

## 一、从 .cpp 到可执行文件的完整流程

```mermaid
flowchart LR
    SRC[".cpp 源文件"] -->|预处理 cpp| PP[".i 预处理文件"]
    PP -->|编译 cc1| ASM[".s 汇编文件"]
    ASM -->|汇编 as| OBJ[".o 目标文件\nELF relocatable"]
    OBJ -->|链接 ld| EXE["可执行文件\nELF executable"]
    LIBS[".a/.so 库文件"] --> EXE
```

### 每步的命令

```bash
# 步骤1: 预处理（展开宏、头文件、条件编译）
g++ -E example.cpp -o example.i

# 步骤2: 编译（C++ → 汇编）
g++ -S -masm=intel example.i -o example.s

# 步骤3: 汇编（汇编 → 目标文件）
g++ -c example.s -o example.o

# 步骤4: 链接（目标文件 → 可执行文件）
g++ example.o -o example

# 一步保留所有中间产物
g++ -save-temps -masm=intel example.cpp -o example
```

---

## 二、预处理阶段

预处理器（`cpp`）做三件事：
1. **宏展开**：`#define MAX(a,b) ((a)>(b)?(a):(b))` → 替换所有出现
2. **头文件包含**：`#include <vector>` → 将整个 vector 头文件内容插入
3. **条件编译**：`#ifdef DEBUG ... #endif` → 根据宏是否定义选择代码

```bash
# 查看预处理结果
g++ -E example.cpp | wc -l   # 通常 #include <iostream> 就展开到 10000+ 行！
g++ -E example.cpp | grep -v "^#"  # 过滤掉行号注释，查看真实内容
```

---

## 三、编译阶段（最重要）

这一步将 C++ 转换为汇编，包含所有优化。

```bash
# 不同优化级别的汇编输出对比
g++ -O0 -S -masm=intel example.cpp -o example_O0.s
g++ -O2 -S -masm=intel example.cpp -o example_O2.s
g++ -O3 -S -masm=intel example.cpp -o example_O3.s

# 对比 O0 和 O2 的函数体大小
wc -l example_O0.s example_O2.s

# 在 godbolt.org 上可以实时查看，推荐使用
```

---

## 四、ELF 目标文件的 section

```bash
objdump -h example.o

# 关键 section：
# .text    : 机器码（函数体）
# .data    : 已初始化的全局/静态变量
# .bss     : 未初始化的全局/静态变量（不占文件空间）
# .rodata  : 只读数据（字符串常量、vtable 等）
# .symtab  : 符号表（函数名、变量名）
# .strtab  : 字符串表（符号名的字符串）
# .rel.text: 重定位表（记录哪些地址需要链接时填写）
```

---

## 五、链接阶段

```bash
# 查看链接时的详细过程
g++ -v example.o -o example  # -v 打印所有 ld 命令

# 查看最终可执行文件的 section
readelf -S example

# 查看符号表
nm example | sort

# 查看动态库依赖
ldd example
```

---

## 六、运行实验

```bash
cd phase01_pipeline
make all       # 生成 example.i example.s example.o example
make diff      # 对比 O0 和 O2 的汇编差异
```
