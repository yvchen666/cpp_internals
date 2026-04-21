# Phase 02 — x86-64 指令编码

## 概述

本 Phase 实现一个完整的 x86-64 指令编码器（`Encoder`），能够将高级的汇编指令操作（如 `mov_r64_r64`、`add_r64_r64`、`imul_r64_r64`）转换为正确的机器码字节序列。理解指令编码是实现 JIT 编译器、调试器、二进制分析工具的基础。

---

## 1. x86-64 指令编码格式

x86-64 指令由最多 6 个字段组成，每个字段都是可选的：

```
┌──────────┬────────┬────────────┬─────────┬──────┬─────────────┐
│ Legacy   │  REX   │  Opcode    │  ModRM  │ SIB  │ Disp / Imm  │
│ Prefixes │ Prefix │  (1-3字节) │ (1字节) │(1字节)│ (0-8字节)  │
│ (0-4字节)│ (1字节)│            │         │      │             │
└──────────┴────────┴────────────┴─────────┴──────┴─────────────┘

必须字段：Opcode
可选字段：其余均为可选
```

---

## 2. REX 前缀详解

REX 前缀是 x86-64 中新增的，用于：
1. 将操作数尺寸扩展到 64 位（REX.W）
2. 访问 R8-R15 等扩展寄存器（REX.R/X/B）

### 2.1 REX 字节的位域

```
REX 字节: 0100WRXB

位 7-4: 0100（固定，表示这是 REX 前缀）
位 3:   W（Width）  = 1 时操作数为 64 位（覆盖默认 32 位）
位 2:   R（Reg）    = ModRM.reg 字段的第 4 位（扩展到 R8-R15）
位 1:   X（Index）  = SIB.index 字段的第 4 位
位 0:   B（Base/RM）= ModRM.rm 或 SIB.base 字段的第 4 位
```

### 2.2 REX 前缀的计算

```cpp
uint8_t rex(bool W, bool R, bool X, bool B) {
    return 0x40 | (W<<3) | (R<<2) | (X<<1) | B;
}
```

### 2.3 常见 REX 值

| REX 字节 | 二进制 | 含义 |
|---------|--------|------|
| `0x40` | 0100 0000 | 仅标记为 REX，无实际效果（有时用于消除 REX.B 歧义） |
| `0x48` | 0100 1000 | REX.W = 64 位操作数（最常见） |
| `0x49` | 0100 1001 | REX.W + REX.B（访问 R8-R15 的 rm 字段） |
| `0x4C` | 0100 1100 | REX.W + REX.R（访问 R8-R15 的 reg 字段） |
| `0x4D` | 0100 1101 | REX.W + REX.R + REX.B |

---

## 3. ModRM 字节详解

ModRM 字节出现在大多数指令中，指定操作数来源：

```
ModRM: mod(2位) reg(3位) rm(3位)

   7  6 | 5  4  3 | 2  1  0
  [mod] | [ reg ] | [ rm  ]

mod = 11（0b11）: 两个操作数都是寄存器（寄存器-寄存器操作）
mod = 00（0b00）: rm 是内存地址（无位移）
mod = 01（0b01）: rm 是内存地址 + 8 位位移
mod = 10（0b10）: rm 是内存地址 + 32 位位移
```

### 3.1 ModRM 的计算

```cpp
uint8_t modrm(uint8_t mod, uint8_t reg, uint8_t rm) {
    return (mod << 6) | ((reg & 7) << 3) | (rm & 7);
}
// 只取低 3 位！第 4 位通过 REX.R/B 扩展
```

### 3.2 寄存器编码表

| 编号（3位） | 32位寄存器 | 64位寄存器 | REX.R/B=1时 |
|-----------|-----------|-----------|------------|
| 0 | EAX | RAX | R8 |
| 1 | ECX | RCX | R9 |
| 2 | EDX | RDX | R10 |
| 3 | EBX | RBX | R11 |
| 4 | ESP | RSP | R12 |
| 5 | EBP | RBP | R13 |
| 6 | ESI | RSI | R14 |
| 7 | EDI | RDI | R15 |

**规则**：寄存器编号 0-7 用 3 位编码；8-15 用 3 位（取模 8）+ REX.R 或 REX.B 的第 4 位。

---

## 4. 常见指令编码示例

### 4.1 mov r64, imm64（立即数到 64 位寄存器）

```
格式: REX.W [REX.B] (B8+rd) imm64

mov rax, 0x12345678ABCDEF00：
  48          ← REX.W（64位操作数）
  B8          ← B8 + 0（rax 的编号 0）
  00 EF CD AB 78 56 34 12  ← 立即数（小端序）

mov r9, 0x42：
  49          ← REX.W + REX.B（访问 R8-R15）
  B8 + 1 = B9 ← B8 + (9 & 7 = 1)
  42 00 00 00 00 00 00 00  ← 立即数
```

### 4.2 mov r64, r64（寄存器间复制）

```
格式: REX.W [REX.R] [REX.B] 89 ModRM

mov rax, rdi（rax=0, rdi=7）：
  48          ← REX.W
  89          ← MOV r/m64, r64
  F8          ← ModRM: mod=11, reg=7(rdi), rm=0(rax)
             = 0b11_111_000 = 0xF8

mov r10, rbx（r10=10, rbx=3）：
  4C          ← REX.W + REX.R（reg 字段扩展为 r10）
  89          ← MOV r/m64, r64
  D3          ← ModRM: mod=11, reg=2(r10的低3位), rm=3(rbx)
             = 0b11_010_011 = 0xD3
```

### 4.3 add r64, r64

```
格式: REX.W 01 ModRM

add rax, rcx（rax=0, rcx=1）：
  48          ← REX.W
  01          ← ADD r/m64, r64
  C8          ← ModRM: mod=11, reg=1(rcx), rm=0(rax)
             = 0b11_001_000 = 0xC8
```

### 4.4 imul r64, r64（两操作数乘法）

```
格式: REX.W 0F AF ModRM

imul rax, rcx：
  48          ← REX.W
  0F AF       ← IMUL r64, r/m64（三字节操作码）
  C1          ← ModRM: mod=11, reg=0(rax), rm=1(rcx)
             = 0b11_000_001 = 0xC1
```

注意 IMUL 的 ModRM 中 reg 是目标（结果），rm 是源。

### 4.5 push/pop

```
push rax（编号 0）:
  50          ← 50 + 0（无 REX 前缀，push 默认 64 位）

push r15（编号 15）:
  41          ← REX.B（rm 字段扩展）
  57          ← 50 + (15 & 7 = 7)

pop rax:
  58          ← 58 + 0

pop r15:
  41          ← REX.B
  5F          ← 58 + 7
```

---

## 5. 相对跳转与回填（Backpatching）

### 5.1 短跳转编码

```
jmp rel8（短跳转，-128 到 +127 字节）:
  EB [rel8]
  rel8 = 目标地址 - (当前位置 + 2)
       = 目标地址 - 下一条指令地址

jl rel8（小于则跳转）:
  7C [rel8]
```

### 5.2 回填技术

生成跳转指令时目标地址未知，先用占位符，之后回填：

```cpp
// 1. 发射跳转指令，rel8 先用 0 占位
size_t jmp_rel8() {
    emit(0xEB);
    size_t patch_pos = code_.size();  // 记录占位符的位置
    emit(0x00);                       // 占位
    return patch_pos;
}

// 2. 知道目标地址后，回填正确的偏移量
void patch_rel8(size_t patch_pos) {
    // 目标地址 = 当前位置
    // rel8 = 目标 - (占位符位置 + 1)
    int8_t offset = (int8_t)(code_.size() - patch_pos - 1);
    code_[patch_pos] = (uint8_t)offset;
}
```

### 5.3 回填示例：生成 if-else 结构

```cpp
// 生成: if (a < b) goto taken; goto not_taken;
Encoder enc;

// 比较
enc.cmp_r64_r64(RAX, RCX);

// 条件跳转（先占位）
size_t jl_pos = enc.jl_rel8();  // jl ???

// not_taken 分支代码
enc.mov_r64_imm64(RAX, 0);
size_t jmp_pos = enc.jmp_rel8();  // jmp after_taken

// 回填 jl 的目标（此处是 taken 分支的开始）
enc.patch_rel8(jl_pos);

// taken 分支代码
enc.mov_r64_imm64(RAX, 1);

// 回填 jmp 的目标（此处是 after_taken）
enc.patch_rel8(jmp_pos);

// after_taken:
enc.ret();
```

---

## 6. 完整指令编码流程图

```mermaid
flowchart TD
    A[指令: mov_r64_r64 dst, src] --> B{src >= R8?<br/>需要 REX.R}
    B --> C{dst >= R8?<br/>需要 REX.B}
    C --> D["emit REX: 0x40 | W<<3 | R<<2 | B"]
    D --> E["emit opcode: 0x89"]
    E --> F["emit ModRM: mod=11 | (src&7)<<3 | (dst&7)"]
    F --> G[完成]
```

---

## 7. 指令长度对性能的影响

x86-64 是可变长度指令集（CISC），指令长度从 1 到 15 字节不等：

```
ret           : 1 字节   C3
push rax      : 1 字节   50
pop r15       : 2 字节   41 5F（需要 REX.B）
mov eax, edi  : 2 字节   89 F8
mov rax, rdi  : 3 字节   48 89 F8（需要 REX.W）
mov rax, imm64: 10 字节  48 B8 + 8字节立即数
```

JIT 编译器优化技巧：
- 用 `xor eax, eax` 代替 `mov eax, 0`（节省 3 字节）
- 优先使用 32 位指令（不需要 REX.W，自动零扩展到 64 位）
- 小立即数（-128 到 127）用 8 位编码（rel8/imm8），节省空间

---

## 8. SIB 字节（Scale-Index-Base）

当 ModRM.rm == 4（正好是 ESP/RSP 的编号）且 mod != 11 时，存在歧义，CPU 实际上期望一个 SIB 字节来描述复杂寻址模式：

```
SIB: scale(2位) index(3位) base(3位)

寻址: [base + index * (1<<scale) + disp]
例:   [rbx + rsi*4 + 16]
      base=rbx(3), index=rsi(6), scale=2（4=2^2）

SIB = 10_110_011 = 0x96 + disp8 = 0x10
```

本 Phase 的 Encoder 只处理寄存器-寄存器操作（mod=11），不涉及 SIB。

---

## 9. 验证生成的机器码

### 9.1 用 objdump 反汇编

```bash
# 将 encoder 生成的字节写入文件
python3 -c "import sys; sys.stdout.buffer.write(bytes([0x48,0x89,0xF8,0x48,0x01,0xC8,0xC3]))" > code.bin
objdump -b binary -m i386:x86-64 -D code.bin
# 输出:
# 0: 48 89 f8    mov %rdi,%rax
# 3: 48 01 c8    add %rcx,%rax
# 6: c3          ret
```

### 9.2 用 GDB 验证

```bash
# 在 JIT 代码入口设置断点
gdb ./test_encoder
(gdb) break codegen
(gdb) x/10xb buf.ptr()  # 查看前 10 字节
(gdb) disas/r buf.ptr(), buf.ptr()+20  # 反汇编
```

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| REX.W=1 表示 64 位操作数 | 不加 REX.W 则为 32 位（自动零扩展到 64 位） |
| REX.R 扩展 ModRM.reg 的第 4 位 | 使 reg 字段能表示 R8-R15 |
| REX.B 扩展 ModRM.rm 的第 4 位 | 使 rm 字段能表示 R8-R15 |
| ModRM 中只取寄存器编号的低 3 位 | `reg & 7`，高位通过 REX 扩展 |
| mod=11 表示寄存器-寄存器操作 | 无内存访问 |
| rel8 = 目标 - 下一条指令地址 | 不是目标 - 当前指令地址 |
| IMUL r64, r/m64 中 reg 是目标 | 与 ADD/MOV 相同方向 |
| 小端序立即数 | 最低字节先写 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase02_x86_encoding/test_encoder
```
