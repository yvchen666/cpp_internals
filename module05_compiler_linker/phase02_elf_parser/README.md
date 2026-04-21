# Phase 02 — ELF Parser：手写 ELF64 解析器

## 一、ELF 格式概述

ELF（Executable and Linkable Format）是 Linux 系统上的标准二进制格式，用于：
- **可重定位文件**（`.o`）：编译产出，未链接
- **可执行文件**（无扩展名）：可直接运行
- **共享目标文件**（`.so`）：动态库

```mermaid
graph TD
    ELF["ELF 文件"] --> EH["ELF Header\n(64字节)\n文件类型/机器/入口点"]
    ELF --> PH["Program Header Table\n(PT_LOAD/PT_DYNAMIC等)\n描述运行时内存段"]
    ELF --> SH["Section Header Table\n(每项64字节)\n描述编译时节区"]
    ELF --> DATA["实际数据\n.text/.data/.bss\n.symtab/.strtab 等"]
    EH --> |"e_phoff"| PH
    EH --> |"e_shoff"| SH
    SH --> |"sh_offset/sh_size"| DATA
```

---

## 二、ELF Header（Elf64_Ehdr，64字节）

```cpp
// elf_parser.cpp L23-38
struct Elf64_Ehdr {
    uint8_t    e_ident[16];  // Magic + class + data + version + OS/ABI
    Elf64_Half e_type;       // 文件类型（见下表）
    Elf64_Half e_machine;    // 架构（62=x86-64）
    Elf64_Word e_version;    // ELF版本（通常=1）
    Elf64_Addr e_entry;      // 程序入口点虚拟地址（.o文件为0）
    Elf64_Off  e_phoff;      // Program Header Table 的文件偏移
    Elf64_Off  e_shoff;      // Section Header Table 的文件偏移
    Elf64_Word e_flags;      // 处理器特定标志
    Elf64_Half e_ehsize;     // ELF Header 大小（64字节）
    Elf64_Half e_phentsize;  // 每个 Program Header 的大小
    Elf64_Half e_phnum;      // Program Header 数量
    Elf64_Half e_shentsize;  // 每个 Section Header 的大小（64字节）
    Elf64_Half e_shnum;      // Section Header 数量
    Elf64_Half e_shstrndx;   // 节区名字字符串表的索引（.shstrtab）
};
```

### e_ident 结构（16字节）

```
字节  含义         值
[0]   Magic 0    0x7f
[1]   Magic 1    'E'
[2]   Magic 2    'L'
[3]   Magic 3    'F'
[4]   Class       1=32位, 2=64位
[5]   Data        1=小端(LSB), 2=大端(MSB)
[6]   Version     1=当前版本
[7]   OS/ABI      0=UNIX System V
[8-15] Padding   全零
```

验证 Magic（elf_parser.cpp L118-120）：
```cpp
if (memcmp(ehdr.e_ident, "\x7f" "ELF", 4) != 0) {
    fprintf(stderr, "Not an ELF file!\n"); return 1;
}
```

### e_type 值

| 值 | 含义 | 示例 |
|----|------|------|
| 1 (ET_REL) | 可重定位文件 | `gcc -c` 输出的 `.o` |
| 2 (ET_EXEC) | 可执行文件 | 静态链接的 `a.out` |
| 3 (ET_DYN) | 共享目标 | `.so` 库，或 PIE 可执行文件 |
| 4 (ET_CORE) | Core 文件 | 程序崩溃的内存转储 |

---

## 三、Section Header（Elf64_Shdr，64字节）

```cpp
// elf_parser.cpp L41-52
struct Elf64_Shdr {
    Elf64_Word  sh_name;      // 节区名（在 .shstrtab 中的偏移）
    Elf64_Word  sh_type;      // 节区类型（见下表）
    Elf64_Xword sh_flags;     // 属性标志（SHF_WRITE/ALLOC/EXECINSTR）
    Elf64_Addr  sh_addr;      // 运行时虚拟地址（可重定位文件为0）
    Elf64_Off   sh_offset;    // 在文件中的偏移
    Elf64_Xword sh_size;      // 节区大小（字节）
    Elf64_Word  sh_link;      // 关联节区索引（如 symtab→strtab）
    Elf64_Word  sh_info;      // 附加信息（如 symtab 中第一个全局符号的索引）
    Elf64_Xword sh_addralign; // 对齐要求（2的幂）
    Elf64_Xword sh_entsize;   // 固定大小表的每项大小（0表示非固定大小表）
};
```

### 节区类型（sh_type）

| 类型值 | 名称 | 含义 |
|--------|------|------|
| 0 | SHT_NULL | 无效节区（Section Header Table 的第0项）|
| 1 | SHT_PROGBITS | 程序数据（.text/.data/.rodata）|
| 2 | SHT_SYMTAB | 符号表（完整，包含调试符号）|
| 3 | SHT_STRTAB | 字符串表 |
| 4 | SHT_RELA | 带显式加数的重定位表（64位常用）|
| 8 | SHT_NOBITS | 不占文件空间的节区（.bss）|
| 9 | SHT_REL | 不带显式加数的重定位表（32位常用）|
| 11 | SHT_DYNSYM | 动态符号表（仅运行时需要的符号）|

### 节区属性标志（sh_flags）

```
SHF_WRITE     (0x1)  : 运行时可写
SHF_ALLOC     (0x2)  : 运行时占用内存（需要加载）
SHF_EXECINSTR (0x4)  : 包含可执行指令

常见组合：
  .text  : SHF_ALLOC | SHF_EXECINSTR  (0x6)  可执行，不可写
  .data  : SHF_ALLOC | SHF_WRITE      (0x3)  可写
  .rodata: SHF_ALLOC                  (0x2)  只读
  .bss   : SHF_ALLOC | SHF_WRITE      (0x3)  可写
```

---

## 四、重要节区详解

### .text — 代码节区

```bash
objdump -d -M intel example.o    # 反汇编 .text
readelf -S example.o | grep text  # 查看大小和偏移
```

特点：
- `sh_type = PROGBITS`
- `sh_flags = ALLOC | EXECINSTR`
- 包含函数的机器码

### .data 和 .bss — 数据节区

```cpp
int global_var = 42;     // .data: 初始化，值存在文件中
int uninitialized;       // .bss:  未初始化，不占文件空间，运行时内核清零
```

```
.bss 的 sh_size = N（运行时需要 N 字节）
.bss 的 sh_offset = 某个偏移（但文件中没有实际数据）
.bss 的 sh_type = SHT_NOBITS  ← 区别于 .data 的 SHT_PROGBITS
```

### .rodata — 只读数据

```bash
# 字符串常量
objdump -s -j .rodata example.o   # 以十六进制+ASCII显示
strings example.o                  # 提取所有可打印字符串
```

### .symtab — 符号表（重点）

每个符号条目（`Elf64_Sym`，24字节）：

```cpp
// elf_parser.cpp L54-62
struct Elf64_Sym {
    Elf64_Word  st_name;   // 符号名在 .strtab 中的偏移
    uint8_t     st_info;   // 高4位=binding, 低4位=type
    uint8_t     st_other;  // 可见性（通常为0）
    Elf64_Half  st_shndx;  // 所在节区索引（SHN_UNDEF=0, SHN_ABS=0xfff1）
    Elf64_Addr  st_value;  // 符号值（地址或偏移）
    Elf64_Xword st_size;   // 符号大小（函数体长度，变量大小）
};
```

**st_info 解码（elf_parser.cpp L65-73）**：
```cpp
#define ELF64_ST_BIND(i)  ((i) >> 4)   // 高4位
#define ELF64_ST_TYPE(i)  ((i) & 0xf)  // 低4位

// Binding（绑定类型）：
STB_LOCAL  (0): 本地符号，只在本目标文件可见（static 函数/变量）
STB_GLOBAL (1): 全局符号，所有目标文件可见
STB_WEAK   (2): 弱符号，可被同名强符号覆盖

// Type（符号类型）：
STT_NOTYPE (0): 未指定类型
STT_OBJECT (1): 数据对象（变量）
STT_FUNC   (2): 函数（代码）
STT_SECTION(3): 节区符号
STT_FILE   (4): 源文件名（用于调试）
```

**st_shndx 的特殊值**：
```
SHN_UNDEF  (0)     : 未定义（引用了外部符号，等待链接时解析）
SHN_ABS    (0xfff1): 绝对值符号（地址固定，不受重定位影响）
SHN_COMMON (0xfff2): COMMON 符号（未初始化的全局变量，类似 .bss）
```

### .strtab 和 .shstrtab

```
.strtab:   存放符号名字符串，被 .symtab 引用
.shstrtab: 存放节区名字符串，被 Section Header 引用

格式：以 '\0' 分隔的连续字符串
  偏移0:  '\0'            (第一个字节始终为 null)
  偏移1:  "main\0"
  偏移6:  "printf\0"
  偏移13: "global_var\0"
  ...

访问：shstr + shdrs[i].sh_name   ← 直接指针运算
     strtab + syms[j].st_name
```

### .rela.text — 重定位表

```
每个重定位条目（Elf64_Rela，24字节）：

struct Elf64_Rela {
    Elf64_Addr  r_offset;  // 需要修改的位置（在 .text 中的偏移）
    Elf64_Xword r_info;    // 高32位=符号索引, 低32位=重定位类型
    Elf64_Sxword r_addend; // 加数（填写地址时加上这个值）
};

常见重定位类型（x86-64）：
  R_X86_64_PC32    (2): 32位PC相对地址（call/jmp指令）
  R_X86_64_PLT32   (4): PLT项的PC相对地址（动态链接函数调用）
  R_X86_64_64      (1): 64位绝对地址
  R_X86_64_GOTPCREL(9): GOT项的PC相对偏移（访问全局变量）
```

---

## 五、工具命令速查

```bash
# readelf：分析 ELF 结构
readelf -h example          # ELF Header
readelf -S example          # Section Headers
readelf -s example          # 符号表（.symtab）
readelf -r example.o        # 重定位表
readelf -l example          # Program Headers（段）
readelf --debug-dump=info example  # DWARF调试信息

# objdump：反汇编和内容查看
objdump -d -M intel example      # 反汇编所有代码节区
objdump -D -M intel example      # 反汇编所有节区
objdump -h example               # 节区头概览
objdump -s -j .rodata example    # 查看 .rodata 内容
objdump -t example               # 符号表

# nm：符号表简洁视图
nm example | sort                # 按地址排序
nm -C example                   # 解码 C++ 符号（demangle）
nm -u example                   # 只显示未定义符号

# strings：提取可打印字符串
strings example

# size：节区大小统计
size example                     # text/data/bss 大小
size --format=sysv example       # 更详细
```

---

## 六、代码解析（elf_parser.cpp）

### 解析流程

```
1. 打开文件，读取 Elf64_Ehdr（64字节）
2. 验证 Magic 字节（\x7f ELF）
3. 打印 ELF Header 基本信息

4. lseek 到 e_shoff，读取所有 Section Header
5. 读取 .shstrtab（节区名字符串表）
6. 遍历所有节区，打印名称/类型/偏移/大小

7. 查找 SHT_SYMTAB 节区
8. 通过 sh_link 找到对应的 .strtab
9. 读取所有符号，打印名称/binding/type/值
```

### 关键实现细节

```cpp
// 节区名的获取（shstrtab + 偏移）
shstr + shdrs[i].sh_name        // 直接指针加法

// symtab → strtab 的关联
shdrs[symtab_idx].sh_link       // 存储 strtab 的节区索引

// 符号数量的计算
int nsyms = shdrs[i].sh_size / sizeof(Elf64_Sym);  // 总大小 / 单项大小
```

---

## 七、运行实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase02_elf_parser

# 编译 elf_parser 本身
g++ -O2 elf_parser.cpp -o elf_parser

# 解析可重定位文件（.o）
g++ -c elf_parser.cpp -o elf_parser.o
./elf_parser elf_parser.o

# 解析可执行文件（自己解析自己）
./elf_parser elf_parser

# 解析动态库
./elf_parser /usr/lib/x86_64-linux-gnu/libc.so.6  # 或 /lib/x86_64-linux-gnu/libc.so.6

# 对比 readelf 输出验证正确性：
readelf -S elf_parser.o
readelf -s elf_parser.o | head -30
```

---

## 八、.symtab vs .dynsym

| 特性 | .symtab | .dynsym |
|------|---------|---------|
| 用途 | 完整符号表（含本地符号）| 动态链接符号（最小集合）|
| strip 后 | 被删除 | 保留 |
| 包含调试符号 | 是 | 否 |
| 包含内容 | 所有符号 | 只有导出/导入的符号 |
| 工具 | `nm`, `readelf -s` | `nm -D`, `readelf --dyn-syms` |

```bash
# 查看 .dynsym（动态符号，strip后仍存在）
readelf --dyn-syms /bin/ls | head -20
nm -D /bin/ls | head -20
```

---

## 九、ELF vs PE（Windows）

| 特性 | ELF（Linux/Unix）| PE（Windows）|
|------|-----------------|-------------|
| 文件格式 | ELF | PE/COFF |
| 魔数 | `\x7fELF` | `MZ` |
| 代码节 | `.text` | `.text` |
| 导出符号 | `.dynsym` | Export Table |
| 调试信息 | DWARF（.debug_*）| PDB 文件 |
| 分析工具 | readelf/objdump | dumpbin/PE Explorer |
