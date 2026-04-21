# Module 05 — 编译器与链接器内部原理

## 模块概述

本模块深入探讨 C++ 代码从源文件到可执行文件的完整过程，涵盖编译流水线、ELF 格式、动态链接机制、编译器优化算法、LTO/PGO 以及调试信息格式。

```mermaid
graph TD
    A["Module 05: 编译器与链接器"] --> B["Phase 01: 编译流水线"]
    A --> C["Phase 02: ELF Parser"]
    A --> D["Phase 03: 链接器"]
    A --> E["Phase 04: 编译优化"]
    A --> F["Phase 05: LTO+PGO"]
    A --> G["Phase 06: 调试信息"]

    B --> B1["预处理→编译→汇编→链接\nGIMPLE/LLVM IR\n-save-temps"]
    C --> C1["Elf64_Ehdr/Shdr/Sym\n.text/.data/.bss/.symtab\nreadelf/objdump"]
    D --> D1["静态/动态链接\nGOT/PLT 延迟绑定\nPIC/PIE 位置无关"]
    E --> E1["常量折叠/DCE/内联\n尾递归/循环展开\n别名分析/强度削减"]
    F --> F1["跨TU内联\nfat LTO object\nPGO三步法"]
    G --> G1["DWARF DIE树\n.debug_info/.debug_line\naddr2line/GDB"]
```

---

## 编译流程全景

```
.cpp 源文件
    │
    ▼ cpp（预处理器）
    │  · 展开宏 (#define)
    │  · 插入头文件 (#include)
    │  · 条件编译 (#ifdef)
    │  · 生成 .i 文件
    │
    ▼ cc1（编译器前端）
    │  · 词法分析 → Token 流
    │  · 语法分析 → AST
    │  · 语义分析 → 类型检查、模板实例化
    │  · 中间表示 → GIMPLE (GCC) / LLVM IR
    │  · 优化 Pass → 常量折叠/DCE/内联/向量化等
    │  · 代码生成 → 寄存器分配/指令调度
    │  · 生成 .s 汇编文件
    │
    ▼ as（汇编器）
    │  · 汇编 → 机器码
    │  · 生成 ELF 可重定位目标文件 .o
    │  · 填写符号表 (.symtab)
    │  · 记录重定位需求 (.rela.text)
    │
    ▼ ld（链接器）
       · 符号解析（解决 undefined reference）
       · 重定位（填写真实地址）
       · 节区合并（多个 .o 的 .text 合并）
       · 生成 Program Header（PT_LOAD 段）
       · 输出可执行文件 / .so
```

---

## 关键数据结构速查

### ELF Header

```c
Elf64_Ehdr {
    e_ident[16]  // Magic(\x7fELF) + Class + Data + Version
    e_type       // ET_REL(1) ET_EXEC(2) ET_DYN(3)
    e_machine    // EM_X86_64 = 62
    e_entry      // 入口点地址
    e_shoff      // Section Header Table 偏移
    e_shnum      // 节区数量
    e_shstrndx   // .shstrtab 的索引
}
```

### Section Header

```c
Elf64_Shdr {
    sh_name      // 名称（在 .shstrtab 中的偏移）
    sh_type      // NULL/PROGBITS/SYMTAB/STRTAB/RELA/NOBITS
    sh_flags     // WRITE/ALLOC/EXECINSTR
    sh_offset    // 文件偏移
    sh_size      // 大小
    sh_link      // 关联节区（symtab→strtab）
    sh_entsize   // 固定大小表的单项大小
}
```

### Symbol Entry

```c
Elf64_Sym {
    st_name    // 在 .strtab 中的偏移
    st_info    // (binding<<4) | type
               // binding: LOCAL/GLOBAL/WEAK
               // type: NOTYPE/OBJECT/FUNC
    st_shndx   // 所在节区（0=UNDEF, 0xfff1=ABS）
    st_value   // 地址或偏移
    st_size    // 大小
}
```

---

## 常用工具命令

```bash
# 编译中间产物
g++ -save-temps -masm=intel file.cpp    # 保留 .i .s .o
g++ -E file.cpp                          # 只预处理
g++ -S -masm=intel file.cpp              # 编译到汇编
g++ -c file.cpp                          # 编译到目标文件

# ELF 分析
readelf -h file.o          # ELF Header
readelf -S file.o          # Section Headers
readelf -s file.o          # 符号表 (.symtab)
readelf -r file.o          # 重定位表
readelf --debug-dump=line  # 行号信息
objdump -d -M intel file   # 反汇编
objdump -h file            # 节区概览
nm -C file                 # 符号表（解码C++名称）
ldd file                   # 动态库依赖

# 调试信息
addr2line -e file -Cf 0x<addr>    # 地址→源代码行
strip file                         # 删除调试信息
objcopy --only-keep-debug file file.debug  # 提取调试信息

# 优化分析
g++ -O3 -fopt-info-vec file.cpp    # 向量化报告
g++ -O2 -S -masm=intel file.cpp    # 查看优化后汇编
```

---

## 各 Phase 内容索引

| Phase | 文件 | 核心工具/技术 |
|-------|------|-------------|
| 01_pipeline | example.cpp | -save-temps, -S, GIMPLE/LLVM IR |
| 02_elf_parser | elf_parser.cpp | 手写 ELF 解析，readelf, nm |
| 03_linker | got_plt_demo.cpp | GOT/PLT, -static, ldd, objdump -R |
| 04_optimizations | opt_demo.cpp | objdump 对比 -O0/-O2/-O3 汇编 |
| 05_lto_pgo | a.cpp + b.cpp | -flto, -fprofile-generate/use |
| 06_debug_info | debug_demo.cpp | -g, addr2line, GDB, readelf --debug-dump |

---

## 构建与运行

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j$(nproc)

# Phase 01: 手动实验（查看中间产物）
cd ../module05_compiler_linker/phase01_pipeline
g++ -save-temps -masm=intel example.cpp -o example

# Phase 02: 解析 ELF
cd ../phase02_elf_parser
g++ elf_parser.cpp -o elf_parser
./elf_parser elf_parser   # 自己解析自己

# Phase 03: GOT/PLT
cd ../phase03_linker
g++ got_plt_demo.cpp -o got_plt_demo
objdump -d -M intel got_plt_demo | grep -A 5 "@plt"

# Phase 04: 优化对比
cd ../phase04_optimizations
g++ -O0 -S -masm=intel opt_demo.cpp -o O0.s
g++ -O2 -S -masm=intel opt_demo.cpp -o O2.s
diff O0.s O2.s

# Phase 05: LTO 对比
cd ../phase05_lto_pgo
g++ -O2 a.cpp b.cpp -o no_lto
g++ -O2 -flto a.cpp b.cpp -o with_lto
objdump -d -M intel with_lto | grep -A 15 "<main>"

# Phase 06: 调试信息
cd ../phase06_debug_info
g++ -g debug_demo.cpp -o debug_demo
gdb -batch -ex "b level3" -ex "run" -ex "bt" ./debug_demo
```

---

## 知识体系关联

```
Phase 01 (编译流水线)
  ↓ 生成 ELF 文件
Phase 02 (ELF Parser)
  ↓ 理解节区后看链接
Phase 03 (链接器)
  ↓ 理解优化使能机制
Phase 04 (编译优化)
  ↓ 跨文件优化
Phase 05 (LTO/PGO)
  ↓ 优化后调试需要信息
Phase 06 (调试信息)
```

每个 phase 都建立在前一个的理解基础上，形成完整的编译器工具链知识体系。
