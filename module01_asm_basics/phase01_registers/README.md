# Phase 01 — x86-64 寄存器 / 指令集 / 寻址模式

## 一、寄存器全图

x86-64 共有 16 个通用寄存器，每个都有 64/32/16/8 bit 的子寄存器视图：

```mermaid
graph TD
    subgraph RAX["RAX (64-bit)"]
        EAX["EAX (低32位)"]
        AX["AX (低16位)"]
        AH["AH (位8-15)"]
        AL["AL (位0-7)"]
    end
    subgraph RBX["RBX (64-bit)"]
        EBX --> BX --> BH/BL
    end
    subgraph RCX["RCX — 循环计数器"]
        ECX --> CX --> CH/CL
    end
    subgraph RDX["RDX — 乘除扩展"]
        EDX --> DX --> DH/DL
    end
    subgraph RSI["RSI — 源索引 / 参数2"]
    end
    subgraph RDI["RDI — 目标索引 / 参数1"]
    end
    subgraph RSP["RSP — 栈指针 (永远指向栈顶)"]
    end
    subgraph RBP["RBP — 帧指针"]
    end
    subgraph R8_R15["R8-R15 — 额外通用寄存器"]
        R8 --> R8D --> R8W --> R8B
    end
```

| 寄存器 | 64-bit | 32-bit | 16-bit | 8-bit(低) | 用途 |
|--------|--------|--------|--------|-----------|------|
| 累加器 | RAX | EAX | AX | AL | 返回值、乘除 |
| 基址   | RBX | EBX | BX | BL | 通用（callee-saved）|
| 计数器 | RCX | ECX | CX | CL | 参数4、rep 计数 |
| 数据   | RDX | EDX | DX | DL | 参数3、乘除高位 |
| 源索引 | RSI | ESI | SI | SIL | 参数2、字符串源 |
| 目标   | RDI | EDI | DI | DIL | 参数1、字符串目标 |
| 栈指针 | RSP | ESP | SP | SPL | **永远指向栈顶** |
| 帧指针 | RBP | EBP | BP | BPL | 帧基址（callee-saved）|
| 新增   | R8-R15| R8D-R15D| R8W-R15W| R8B-R15B | 参数5-6 等 |

**关键**：写 EAX 时，RAX 的高 32 位自动清零（x86-64 零扩展规则）。
写 AX/AL/AH 时，高位**不清零**（历史遗留）。

---

## 二、RFLAGS 标志寄存器

```
RFLAGS 中重要位：
Bit 0  CF  进位标志（Carry Flag）
Bit 2  PF  奇偶标志
Bit 4  AF  辅助进位
Bit 6  ZF  零标志（Zero Flag）— 结果为零时置1
Bit 7  SF  符号标志（Sign Flag）— 结果为负时置1
Bit 8  TF  陷阱标志（单步调试）
Bit 9  IF  中断使能
Bit 11 OF  溢出标志（Overflow Flag）
```

条件跳转都依赖 RFLAGS：
- `je`  = jump if ZF=1
- `jne` = jump if ZF=0
- `jl`  = jump if SF≠OF（有符号小于）
- `jb`  = jump if CF=1（无符号小于）

---

## 三、寻址模式

```
语法：[base + index*scale + displacement]

base        : 任意寄存器
index       : 任意寄存器（除 RSP）
scale       : 1, 2, 4, 8
displacement: 8/32-bit 立即数偏移
```

| 模式 | 示例 | 含义 |
|------|------|------|
| 立即数 | `mov rax, 42` | rax = 42 |
| 寄存器 | `mov rax, rbx` | rax = rbx |
| 直接内存 | `mov rax, [0x1000]` | rax = mem[0x1000] |
| 间接 | `mov rax, [rbx]` | rax = mem[rbx] |
| 基址+偏移 | `mov rax, [rbp-8]` | rax = mem[rbp-8]（局部变量）|
| 基址+索引 | `mov rax, [rbx+rcx*8]` | rax = mem[rbx + rcx*8]（数组）|
| 完整 SIB | `mov eax, [rbx+rcx*4+16]` | 数组加偏移 |

**数组访问示例**：`int arr[10]; arr[i]` 对应 `mov eax, [arr_base + rsi*4]`

---

## 四、AT&T 语法 vs Intel 语法

| 特征 | Intel | AT&T |
|------|-------|------|
| 操作数顺序 | `dst, src` | `src, dst` |
| 立即数 | `42` | `$42` |
| 寄存器 | `rax` | `%rax` |
| 内存 | `[rbp-4]` | `-4(%rbp)` |
| 大小后缀 | 无（由操作数决定）| `movl`, `movq` 等 |
| 示例 | `mov rax, 42` | `movq $42, %rax` |

**本项目全部使用 Intel 语法**（`.intel_syntax noprefix`），更直观。

---

## 五、常用指令分类

### 数据传送
```asm
mov  rax, rbx      ; rax = rbx
mov  rax, [rbp-8]  ; rax = *(rbp-8)
mov  [rbp-8], rax  ; *(rbp-8) = rax
lea  rax, [rbp-8]  ; rax = rbp-8 (load effective address, 不访存)
movzx rax, al      ; 零扩展：rax = (uint64_t)al
movsx rax, eax     ; 符号扩展：rax = (int64_t)(int32_t)eax
xchg rax, rbx      ; 原子交换
```

### 算术运算
```asm
add  rax, rbx      ; rax += rbx
sub  rax, rbx      ; rax -= rbx
imul rax, rbx      ; rax *= rbx (有符号)
imul rax, rbx, 7   ; rax = rbx * 7 (三操作数)
idiv rcx           ; rdx:rax / rcx, 商→rax, 余→rdx
inc  rax           ; rax++
dec  rax           ; rax--
neg  rax           ; rax = -rax
```

### 逻辑/位操作
```asm
and  rax, rbx      ; rax &= rbx
or   rax, rbx      ; rax |= rbx
xor  rax, rax      ; rax = 0 (比 mov rax,0 更快!)
not  rax           ; rax = ~rax
shl  rax, 3        ; rax <<= 3 (左移=乘8)
shr  rax, 3        ; rax >>= 3 (逻辑右移)
sar  rax, 3        ; rax >>= 3 (算术右移，保留符号)
```

### 跳转
```asm
cmp  rax, rbx      ; 设置 flags（rax-rbx 但不存结果）
test rax, rax      ; 设置 flags（rax & rax，检测是否为0）
jmp  label         ; 无条件跳转
je   label         ; jump if equal (ZF=1)
jne  label         ; jump if not equal (ZF=0)
jl   label         ; jump if less (signed)
jg   label         ; jump if greater (signed)
jb   label         ; jump if below (unsigned)
call func          ; 调用函数（push rip; jmp func）
ret                ; 返回（pop rip）
```

---

## 六、运行实验

```bash
cd module01_asm_basics && mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Debug
make phase01_test
./phase01_registers/phase01_test
```

用 objdump 反汇编验证：
```bash
objdump -d -M intel phase01_registers/phase01_test | grep -A 20 "add_two"
```
