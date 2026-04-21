# Phase 06 — 调试信息：DWARF 格式

## 一、调试信息的作用

当你在 GDB 中看到 `#0 level3 (x=12) at debug_demo.cpp:7`，背后是 DWARF 调试信息在工作：

```mermaid
graph TD
    SRC["debug_demo.cpp\n源代码"] -->|"-g 编译"| OBJ[".o 文件\n含 DWARF 节区"]
    OBJ --> EXE["可执行文件\n含调试信息"]
    EXE -->|"地址 0x40115a"| DWARF["DWARF 数据库"]
    DWARF -->|"查找"| INFO["debug_demo.cpp:7\nlevel3(x=12)"]
```

没有调试信息：
```
#0  0x000000000040115a in ?? ()
#1  0x0000000000401178 in ?? ()
```

有调试信息（-g）：
```
#0  level3 (x=12) at debug_demo.cpp:7
#1  level2 (x=6)  at debug_demo.cpp:13
#2  level1 (x=5)  at debug_demo.cpp:17
#3  main ()       at debug_demo.cpp:21
```

---

## 二、DWARF 格式基础

DWARF（Debugging With Attributed Record Formats）是 Linux/Unix 上的标准调试信息格式，当前主流版本是 DWARF 4/5。

### DIE（Debugging Information Entry）树

DWARF 用**树形结构**描述程序：

```
DW_TAG_compile_unit (编译单元，对应一个 .cpp 文件)
├── DW_TAG_subprogram "level3"        (函数)
│   ├── DW_AT_name: "level3"
│   ├── DW_AT_low_pc: 0x40115a        (函数起始地址)
│   ├── DW_AT_high_pc: 0x40117a       (函数结束地址)
│   ├── DW_AT_file: "debug_demo.cpp"
│   ├── DW_AT_line: 7
│   └── DW_TAG_formal_parameter "x"   (参数)
│       ├── DW_AT_name: "x"
│       ├── DW_AT_type: → int_type
│       └── DW_AT_location: DW_OP_reg0 rdi  (参数在 rdi 寄存器中)
├── DW_TAG_subprogram "level2"
│   └── ...
├── DW_TAG_base_type "int"
│   ├── DW_AT_name: "int"
│   ├── DW_AT_byte_size: 4
│   └── DW_AT_encoding: DW_ATE_signed
└── ...
```

---

## 三、DWARF 节区详解

### .debug_info — 主信息库

```bash
readelf --debug-dump=info debug_demo | head -100

# 输出示例：
# <1><51>: Abbrev Number: 4 (DW_TAG_subprogram)
#    <52>   DW_AT_name        : level3
#    <5a>   DW_AT_decl_file   : 1 (debug_demo.cpp)
#    <5b>   DW_AT_decl_line   : 7
#    <5c>   DW_AT_low_pc      : 0x401156
#    <64>   DW_AT_high_pc     : 0x24 (offset from low_pc)
#    <6c>   DW_AT_frame_base  : 1 byte block: 9c (DW_OP_call_frame_cfa)
```

`.debug_info` 包含所有 DIE，但使用 `.debug_abbrev` 中定义的**缩写代码**来压缩重复的标签+属性组合。

### .debug_abbrev — 缩写表

为了节省空间，DWARF 将常用的 Tag+Attribute 组合定义为缩写编号：

```
Abbrev Number: 4 定义：
  DW_TAG_subprogram
  DW_AT_name      (string)
  DW_AT_decl_file (data1)
  DW_AT_decl_line (data1)
  DW_AT_low_pc    (addr)
  DW_AT_high_pc   (data8)
  DW_AT_frame_base(exprloc)
  DW_AT_sibling   (ref4)

.debug_info 中只写：
  <4>  "level3"  1  7  0x401156  0x24  ...
  而不是重复写每个属性名称
```

### .debug_line — 行号表

将机器码地址映射到源代码行号：

```bash
readelf --debug-dump=line debug_demo | head -50

# 输出：行号状态机
# Address            Line  Column  File  ISA  Discriminator  Flags
# 0x0000000000401156  7    0       1     0    0              is_stmt
# 0x000000000040116a  8    5       1     0    0              is_stmt
# 0x0000000000401179  9    1       1     0    0              is_stmt end_sequence
```

`.debug_line` 使用**行号状态机（Line Number State Machine）**压缩数据：不存储每个地址的行号，而是存储增量变化（"下一条指令跳到下一行"等操作码）。

### .debug_frame / .eh_frame — 栈展开信息

```
用途：
  1. GDB backtrace：如何从当前栈帧找到调用者的栈帧
  2. C++ 异常处理：unwinding 过程中如何恢复寄存器

CFA（Canonical Frame Address）：定义每一帧的基地址
  通常是 RSP + N 或 RBP

CFI（Call Frame Instruction）：描述每条指令后的帧状态变化
```

```bash
objdump --dwarf=frames debug_demo | head -50
# 输出 CFI 指令序列
```

---

## 四、addr2line：地址转源代码行号

```bash
# 编译（带调试信息）
g++ -g debug_demo.cpp -o debug_demo

# 找到 level3 函数的地址
nm debug_demo | grep level3
# 输出: 0000000000401156 T _Z6level3i

# addr2line 转换
addr2line -e debug_demo 0x401156
# 输出: /path/to/debug_demo.cpp:7

addr2line -e debug_demo -f 0x401156
# 输出:
# level3   ← 函数名（需要 demangle 用 -C）
# /path/to/debug_demo.cpp:7

addr2line -e debug_demo -Cf 0x401156
# 输出（-C 解码 C++ 符号）:
# level3(int)
# /path/to/debug_demo.cpp:7
```

### addr2line 的内部工作原理

```
1. 读取 .debug_line 节区，构建地址→行号映射
2. 二分查找：找到最后一个地址 <= 查询地址的条目
3. 从 .debug_info 的 DW_TAG_subprogram 找到函数名
4. 从 .debug_info 的 DW_AT_decl_file 找到文件名
```

---

## 五、GDB 如何使用 DWARF

### 断点设置

```
b level3
→ GDB 在 .debug_info 中搜索 DW_TAG_subprogram 且 DW_AT_name="level3"
→ 找到 DW_AT_low_pc = 0x401156
→ 在 0x401156 处插入 int3（0xCC 断点指令）
```

### 变量值打印

```
p x    (在 level3 中)
→ GDB 查找 level3 的 DW_TAG_formal_parameter "x"
→ 找到 DW_AT_location: DW_OP_reg0 rdi（参数在 rdi 寄存器）
→ 读取 rdi 寄存器的值并格式化打印
```

但优化（-O2）会使变量"消失"：
```
p x
→ value optimized out    ← 寄存器被重用，原始值不再存在
```

### 回溯（Backtrace）

```
bt
→ 从 RSP/RBP 开始
→ 查 .eh_frame 的 CFA 规则，找到调用者的返回地址
→ 用返回地址在 .debug_line 中查找源代码位置
→ 递归向上
```

---

## 六、调试信息对性能的影响

### 编译时

```
文件大小影响（典型 C++ 程序）：
  -g0 : 2MB
  -g1 : 4MB   (+100%)  [只有行号，无变量信息]
  -g2 : 8MB   (+300%)  [标准调试信息]（-g 的默认值）
  -g3 : 12MB  (+500%)  [包含宏定义信息]

编译时间影响：约 +20-40%（写入调试信息到 .o）
```

### 运行时

**调试信息本身不影响运行时性能**（存在 ELF 节区中，不加载到执行内存）。

但 `-g` 与 `-O2` 组合的微妙影响：

```
调试版本（-g -O0）vs 发布版本（-g -O2）：
  -O0 :  无优化，慢（标量、无内联）
  -O2 :  标准优化，快
  -O2 -g: 优化 + 保留调试信息，性能 = -O2，但可调试

注意：-O2 下调试体验差（变量优化掉、行号跳跃）
推荐调试用：g++ -Og -g  （Og = 调试友好的优化）
```

### strip：删除调试信息

```bash
# 发布时删除调试信息（减小文件大小，但仍可运行）
strip debug_demo           # 删除 .symtab 和调试节区
strip --strip-debug debug_demo  # 只删除调试节区，保留符号

# 分离调试信息（生产常用：运行时不带调试，需要时加载）
objcopy --only-keep-debug debug_demo debug_demo.debug  # 提取调试信息
strip --strip-debug debug_demo                          # 删除原文件中的调试信息
objcopy --add-gnu-debuglink=debug_demo.debug debug_demo # 添加链接

# GDB 会自动查找 .debug 文件（或在 /usr/lib/debug/）
gdb ./debug_demo  # 会自动加载 debug_demo.debug
```

---

## 七、代码示例解析（debug_demo.cpp）

```cpp
void level3(int x) {
    printf("level3: x = %d\n", x);  // GDB 在此设断点
}
void level2(int x) { level3(x * 2); }
void level1(int x) { level2(x + 1); }
int main() {
    level1(5);
    return 0;
}
```

调用链：`main(5) → level1(5) → level2(6) → level3(12)`

```bash
# 验证调试信息
g++ -g debug_demo.cpp -o debug_demo

# 用 GDB 验证回溯
gdb -batch -ex "b level3" -ex "run" -ex "bt" ./debug_demo
# 期望输出：
# Breakpoint 1, level3 (x=12) at debug_demo.cpp:7
# #0  level3 (x=12) at debug_demo.cpp:7
# #1  0x... in level2 (x=6)  at debug_demo.cpp:13
# #2  0x... in level1 (x=5)  at debug_demo.cpp:17
# #3  0x... in main ()       at debug_demo.cpp:21
```

---

## 八、实验命令

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase06_debug_info

# 编译（带调试信息）
g++ -g debug_demo.cpp -o debug_demo
g++ -O2 -g debug_demo.cpp -o debug_demo_O2

# 查看 DWARF 调试信息
readelf --debug-dump=info debug_demo | grep -A 20 "DW_TAG_subprogram"
readelf --debug-dump=line debug_demo | head -40

# addr2line 演示
ADDR=$(nm debug_demo | grep " T _Z6level3i" | awk '{print $1}')
addr2line -e debug_demo -Cf 0x$ADDR

# 对比文件大小（带调试 vs 不带调试 vs strip）
g++ debug_demo.cpp -o debug_no_g
g++ -g debug_demo.cpp -o debug_with_g
strip -o debug_stripped debug_with_g
ls -lh debug_no_g debug_with_g debug_stripped

# 查看节区大小对比
size --format=sysv debug_no_g | grep -E "debug|total"
size --format=sysv debug_with_g | grep -E "debug|total"

# GDB 演示
gdb -batch -ex "b level3" -ex "run" -ex "bt" -ex "p x" ./debug_demo
```

---

## 九、DWARF 调试信息级别

| 选项 | 包含内容 | 文件大小 | 调试能力 |
|------|---------|---------|---------|
| `-g0` | 无 | 最小 | 无调试 |
| `-g1` | 函数名+行号 | 小 | bt，无变量 |
| `-g2`（`-g`）| 完整类型/变量/行号 | 标准 | 完整调试 |
| `-g3` | g2 + 宏定义 | 大 | 调试宏 |
| `-ggdb3` | GCC 扩展DWARF | 大 | 最佳GDB体验 |

**推荐组合**：
- 开发：`-Og -g`（调试友好优化 + 完整调试信息）
- 发布：`-O2 -g`（优化 + 调试信息，然后 strip + 保留独立 .debug 文件）
- 生产崩溃分析：保存独立的 `.debug` 文件，与 addr2line 配合
