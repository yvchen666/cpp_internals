# Phase 02 — System V AMD64 ABI 调用约定

> **核心问题**：两个函数之间如何安全地传递参数、共享寄存器、管理栈？
> 调用约定（Calling Convention）是这些规则的完整规范，是所有 C/C++ 互操作、汇编混合编程的基础。

---

## 一、什么是 ABI？

ABI（Application Binary Interface）比 API 更底层——它规定了二进制级别的接口：

| 层次 | 内容 |
|------|------|
| API | 函数名、参数类型、返回值类型（C/C++ 源码级） |
| ABI | 参数在哪个寄存器/栈位置传递，谁保存哪些寄存器，栈如何对齐，数据类型大小 |

Linux x86-64 使用 **System V AMD64 ABI**（SysV ABI），macOS x86-64 也使用同一规范。Windows x64 使用不同的规范（本文末尾有对比）。

理解 ABI 对以下场景至关重要：
- 手写汇编函数与 C/C++ 互调
- 理解调试器（GDB）的栈回溯（backtrace）
- 编写 JIT 编译器
- 理解性能瓶颈（寄存器 vs 栈参数）

---

## 二、整数参数传递规则

### 2.1 前 6 个整数/指针参数：寄存器传递

```
参数位置   寄存器（64-bit）   寄存器（32-bit）   用途
  第1个      RDI               EDI              目标操作数（历史来源）
  第2个      RSI               ESI              源操作数
  第3个      RDX               EDX              乘法/除法扩展
  第4个      RCX               ECX              计数器
  第5个      R8                R8D              扩展参数
  第6个      R9                R9D              扩展参数
```

记忆口诀（英文首字母）：**"Di Si Dx Cx R8 R9"**

对应代码 `sum6(a, b, c, d, e, f)` 的汇编：

```asm
; int sum6(int a, int b, int c, int d, int e, int f)
; 调用方：将 a放EDI, b放ESI, c放EDX, d放ECX, e放R8D, f放R9D
; 然后执行 call sum6
sum6:
    mov  eax, edi      ; eax = a (返回值寄存器 = 第1个参数)
    add  eax, esi      ; eax += b
    add  eax, edx      ; eax += c
    add  eax, ecx      ; eax += d
    add  eax, r8d      ; eax += e
    add  eax, r9d      ; eax += f
    ret                ; 返回 EAX（32-bit 整数自动零扩展到 RAX 的高32位）
```

注意：没有 `push rbp` 序言，因为这是叶函数且无局部变量——这是最高效的函数形式。

### 2.2 超过 6 个参数：压栈传递

第 7、8、... 个参数**从右向左**压入调用方的栈（`call` 指令执行前）：

```
调用方执行 call 之前的栈（高→低地址）:
  ...
  [rsp+8]  = g  (第7个参数，先压入，偏移较大)
  [rsp+0]  = h  (第8个参数，最后压入，在栈顶)

call 指令执行后（push return address，rsp-=8）:
  [rsp+16] = g
  [rsp+8]  = h
  [rsp+0]  = return address

被调函数执行 push rbp（rsp-=8）后:
  [rsp+24] = g  →  [rbp+16] = g
  [rsp+16] = h  →  [rbp+8]  = h     ← 等等，重新推导
```

**精确推导**：

```
进入 sum8 时（call 刚执行完）:
  RSP 指向 return address
  [rsp+0]  = return address
  [rsp+8]  = g  (第7个参数)
  [rsp+16] = h  (第8个参数)

执行 push rbp（rsp -= 8）后:
  [rsp+0]  = saved RBP    ← RSP 在这里
  [rsp+8]  = return address
  [rsp+16] = g
  [rsp+24] = h

执行 mov rbp, rsp 后（RBP = RSP 此时的值）:
  [rbp+0]  = saved RBP
  [rbp+8]  = return address
  [rbp+16] = g    ← sum8 从 [rbp+16] 读 g
  [rbp+24] = h    ← sum8 从 [rbp+24] 读 h
```

```asm
; int sum8(int a,b,c,d,e,f,g,h) — 参数 g,h 在栈上
sum8:
    push rbp
    mov  rbp, rsp
    mov  eax, edi          ; a (EDI)
    add  eax, esi          ; b (ESI)
    add  eax, edx          ; c (EDX)
    add  eax, ecx          ; d (ECX)
    add  eax, r8d          ; e (R8D)
    add  eax, r9d          ; f (R9D)
    add  eax, [rbp+16]     ; g ← 从栈读取（dword，4字节）
    add  eax, [rbp+24]     ; h ← 从栈读取
    pop  rbp
    ret
    ; 重要：被调方不负责清理栈上的参数！
    ; 调用方在 call 返回后自行恢复 RSP（add rsp, 16 或等价操作）
```

---

## 三、浮点参数：XMM 寄存器

浮点参数（`float`/`double`）使用 **XMM0–XMM7** 传递，与整数参数**独立计数**：

```c
// void f(int a, double b, int c, double d, float e)
//   a   → EDI   (第1个整数参数)
//   b   → XMM0  (第1个浮点参数)
//   c   → ESI   (第2个整数参数)
//   d   → XMM1  (第2个浮点参数)
//   e   → XMM2  (第3个浮点参数)
```

返回值规则：

| 返回类型 | 寄存器 |
|----------|--------|
| int/long/指针（≤64bit） | RAX |
| 128-bit 整数 | RDX:RAX |
| float/double | XMM0 |
| 小结构体（≤16字节，仅整数字段） | RAX（或 RAX:RDX） |
| 大结构体（>16字节） | 通过隐式指针（见第七节） |

---

## 四、完整寄存器分类表

```
┌──────────────────────────────────────────────────────────────────┐
│              Caller-saved（调用者保存 / 易失性寄存器）             │
│  调用方若需在 call 后继续使用这些值，必须在 call 前自行保存          │
├───────────────┬──────────────────────────────────────────────────┤
│  RAX          │ 返回值；整数乘法高位结果                           │
│  RCX          │ 第4个整数参数；rep 前缀循环计数                    │
│  RDX          │ 第3个整数参数；乘除法高位                          │
│  RSI          │ 第2个整数参数；串操作源地址                        │
│  RDI          │ 第1个整数参数；串操作目标地址                      │
│  R8           │ 第5个整数参数                                    │
│  R9           │ 第6个整数参数                                    │
│  R10          │ 临时（Linux syscall 编号通过 RAX，R10 是第4个参数） │
│  R11          │ 临时；syscall 会修改 R11 和 RFLAGS                │
│  XMM0-XMM7   │ 浮点参数寄存器和返回值                             │
│  XMM8-XMM15  │ 临时浮点寄存器                                    │
│  RFLAGS       │ 条件标志（ZF/CF/SF/OF 等）                       │
└───────────────┴──────────────────────────────────────────────────┘

┌──────────────────────────────────────────────────────────────────┐
│              Callee-saved（被调者保存 / 非易失性寄存器）            │
│  被调函数若要使用这些寄存器，必须先 push 保存，返回前 pop 恢复       │
├───────────────┬──────────────────────────────────────────────────┤
│  RBX          │ 通用（无特定 ABI 角色）                           │
│  RBP          │ 帧指针（可选使用，但通常需要保存）                   │
│  R12          │ 通用                                             │
│  R13          │ 通用                                             │
│  R14          │ 通用                                             │
│  R15          │ 通用                                             │
└───────────────┴──────────────────────────────────────────────────┘

特殊角色（不随意修改）:
  RSP  — 栈指针，始终指向当前栈顶，函数返回前必须恢复
  RIP  — 指令指针（程序计数器），不可直接修改
```

---

## 五、栈帧结构（Stack Frame）

### 5.1 标准序言与尾声

```asm
; ==================== 序言（Prologue）====================
my_func:
    push rbp           ; 1. 将调用方的 RBP 保存到栈（callee-saved 义务）
    mov  rbp, rsp      ; 2. 建立帧基址（RBP 现在指向当前栈帧基部）
    sub  rsp, N        ; 3. 分配局部变量空间（N 必须是 16 的倍数）

    ; ... 函数体 ...

; ==================== 尾声（Epilogue）====================
    mov  rsp, rbp      ; 4. 恢复 RSP（释放全部局部变量）
    pop  rbp           ; 5. 恢复调用方的 RBP
    ret                ; 6. 弹出 return address，跳回调用方

; 等价写法（leave 指令 = 步骤 4+5）：
    leave
    ret
```

### 5.2 完整栈帧布局图

```
高地址
  ┌──────────────────────────┐
  │     ... 调用方帧 ...      │
  │  [rbp+24]  第8个参数 h   │  ← 调用方调用前压入（sum8 场景）
  │  [rbp+16]  第7个参数 g   │
  │  [rbp+8]   return addr   │  ← call 指令自动压入
  │  [rbp+0]   saved RBP     │  ← push rbp 压入 ← RBP 指向此处
  ├──────────────────────────┤
  │  [rbp-8]   local var a   │  ← sub rsp, 16 分配
  │  [rbp-16]  local var b   │
  └──────────────────────────┘  ← RSP（局部变量分配后）
       红区（128字节）
  ┌──────────────────────────┐
  │  [rsp-1]                 │
  │      ...                 │  叶函数可免费使用此区域
  │  [rsp-128]               │
  └──────────────────────────┘
低地址
```

### 5.3 `stack_frame_demo` 完整标注

```asm
; long stack_frame_demo(int x)  — 计算 (x*2) * (x+10)
stack_frame_demo:
    push rbp               ; RSP -= 8，保存调用方 RBP
    mov  rbp, rsp          ; RBP = RSP（帧基址）
    sub  rsp, 16           ; RSP -= 16，分配 a(8B) + b(8B)
                           ; 此时 RSP 仍然 16 字节对齐

    ; long a = (long)x * 2
    movsx rax, edi         ; 符号扩展 int→long（重要！负数时必须用 movsx）
    imul  rax, rax, 2      ; rax *= 2
    mov   [rbp-8], rax     ; a = rax（存入局部变量）

    ; long b = (long)x + 10
    movsx rax, edi         ; 再次符号扩展
    add   rax, 10
    mov   [rbp-16], rax    ; b = rax

    ; return a * b
    mov   rax, [rbp-8]     ; rax = a
    imul  rax, [rbp-16]    ; rax *= b（结果在 RAX）

    ; 尾声
    mov   rsp, rbp         ; 恢复 RSP（释放 a、b 的空间）
    pop   rbp              ; 恢复调用方 RBP
    ret                    ; 返回（RAX 中已有结果）
```

### 5.4 栈对齐要求（16 字节）

SysV ABI 强制要求：**在执行 `call` 指令之前，RSP 必须是 16 字节对齐的**。

```mermaid
sequenceDiagram
    participant Caller
    participant Stack
    participant Callee

    Note over Caller: RSP % 16 == 0 (调用前对齐)
    Caller->>Stack: call func
    Note over Stack: 压入 8 字节 return addr
    Note over Stack: RSP % 16 == 8 (进入 Callee 时)
    Callee->>Stack: push rbp (RSP -= 8)
    Note over Stack: RSP % 16 == 0 (恢复 16 字节对齐)
    Callee->>Stack: sub rsp, 16N (分配局部变量)
    Note over Stack: RSP % 16 == 0 (保持对齐)
    Callee->>Stack: leave + ret
    Note over Caller: RSP % 16 == 0 (回到调用前状态)
```

违反对齐的后果：
- SSE/AVX 对齐访问指令（`movaps`、`vmovdqa`）会产生 `#GP` 异常（segfault）
- 性能下降（即使不 segfault，未对齐访问也更慢）

---

## 六、红区（Red Zone）

### 6.1 定义

在 RSP 以下连续 **128 字节**的区域，由 ABI 保证不被异步事件（信号处理、中断）破坏：

```
  [RSP+0]   ← RSP（当前栈顶）
  [RSP-1]   ┐
  [RSP-2]   │
    ...      │  红区（128 字节）
  [RSP-128] ┘  ← 红区底部
```

### 6.2 叶函数利用红区

**叶函数**（leaf function）= 函数体内不包含 `call` 指令的函数。

叶函数可以直接使用红区存储临时数据，**无需修改 RSP**，省去序言开销：

```asm
; long red_zone_demo(long x)  — 返回 2*x
red_zone_demo:
    ; 叶函数：不调用任何子函数
    ; 无需 push rbp / sub rsp
    mov  [rsp-8],  rdi    ; 将 x 暂存到红区 [rsp-8]
    mov  [rsp-16], rdi    ; 再存一份到 [rsp-16]
    mov  rax, [rsp-8]     ; 读回 x
    add  rax, [rsp-16]    ; rax = x + x = 2x
    ret
```

### 6.3 红区的适用边界

| 场景 | 红区安全性 | 原因 |
|------|-----------|------|
| 普通叶函数 | 安全 | ABI 保证 |
| 调用其他函数之前 | **不安全** | call 会压入 return addr，覆盖红区顶部 |
| 信号处理函数内部 | **不安全** | 内核投递信号时可能覆盖红区 |
| 内核代码 | **不安全** | 内核禁用红区（通常编译加 `-mno-red-zone`） |
| 异常处理（setjmp/longjmp） | **不安全** | 可能跨越多层栈帧 |

---

## 七、结构体参数传递规则

SysV ABI 对结构体参数的处理规则如下：

### 7.1 分类算法

将结构体按 **8 字节为一槽**进行分割，对每个槽进行分类：

| 槽的内容 | 分类 | 传递方式 |
|---------|------|----------|
| 整数、指针、bool、枚举 | INTEGER | 下一个空闲整数寄存器（RDI/RSI/...）|
| float、double | SSE | 下一个空闲 XMM 寄存器 |
| long double | X87 | 通过栈传递 |
| 含不可分类字段 | MEMORY | 通过隐式指针（caller 在栈上分配） |

### 7.2 小结构体示例（≤ 16 字节）

```c
// 2个 int：8字节，单槽 INTEGER
struct Pair { int x, y; };
// 调用 f(Pair p) 时，整个结构体打包进 RDI
// 低32位 = p.x，高32位 = p.y

// 2个 double：16字节，两个 SSE 槽
struct Point2D { double x, y; };
// 调用 f(Point2D p) 时：x→XMM0，y→XMM1

// int + double：16字节，整数槽 + SSE 槽
struct Mixed { int id; double val; };
// 调用 f(Mixed m) 时：id→RDI（低32位），val→XMM0
```

### 7.3 大结构体（> 16 字节）：隐式指针

```c
struct Large { int data[8]; };  // 32 字节

// 调用方等价于：
// Large tmp;    // 在栈上分配
// tmp = value;  // 拷贝
// f(&tmp);      // 将地址作为第一个参数（RDI）传入

// 被调函数写结果到 RDI 指向的地址，并将 RAX = RDI
```

---

## 八、`movsx` 与符号扩展

处理 int→long 的转换时，必须使用符号扩展而非零扩展：

```asm
; C: long f(int x) { return (long)x; }
; x 的值在 EDI 中（32位），但 RDI 的高32位可能是垃圾

; 错误！如果 x = -1:
; mov rax, rdi   → rax 高32位是垃圾，不是正确的 -1L

; 正确：movsx（符号扩展）
movsx rax, edi  ; 如果 EDI = 0xFFFFFFFF (-1)，则 RAX = 0xFFFFFFFFFFFFFFFF (-1L)

; 对比：movzx（零扩展，用于无符号类型）
movzx rax, edi  ; 如果 EDI = 0xFFFFFFFF，则 RAX = 0x00000000FFFFFFFF (4294967295UL)
```

---

## 九、Windows x64 ABI 对比

| 项目 | SysV AMD64 (Linux/macOS) | Windows x64 |
|------|--------------------------|-------------|
| 整数参数寄存器 | RDI, RSI, RDX, RCX, R8, R9（6个）| RCX, RDX, R8, R9（4个）|
| 浮点参数寄存器 | XMM0-XMM7（独立计数） | XMM0-XMM3（与整数共享位置）|
| Shadow Space | 不需要 | 调用方必须在栈上预留 32 字节"影子空间" |
| Callee-saved | RBX, RBP, R12-R15 | RBX, RBP, RDI, RSI, R12-R15, XMM6-XMM15 |
| 红区 | 128 字节 | **不存在** |

这就是为什么直接在 Linux 上编译的汇编无法直接在 Windows 运行。

---

## 十、关键规则速记卡

```
┌──────────────────────────────────────────────────────────────┐
│  参数传递（SysV AMD64）                                       │
│  整数: RDI RSI RDX RCX R8 R9  (第7+个压栈，右→左顺序)        │
│  浮点: XMM0 XMM1 ... XMM7    (独立计数)                     │
│                                                              │
│  返回值                                                       │
│  整数/指针: RAX                                              │
│  浮点:     XMM0                                             │
│  大结构体: 通过隐式指针（RDI 传地址，RAX 返回该地址）           │
│                                                              │
│  寄存器保存义务                                               │
│  Callee-saved (被调保存): RBX RBP R12 R13 R14 R15           │
│  Caller-saved (调用者保存): RAX RCX RDX RSI RDI R8 R9 R10 R11│
│                                                              │
│  栈规则                                                       │
│  call 前 RSP 必须 16 字节对齐                                 │
│  红区: [rsp-128..rsp-1]，叶函数可用，有 call 则不可用          │
│  被调方不清理栈上参数（调用方负责）                             │
└──────────────────────────────────────────────────────────────┘
```

---

## 十一、常见陷阱

### 陷阱 1：忘记保存 Callee-saved 寄存器

```asm
; 错误：使用了 R12 但没有保存/恢复
my_func:
    mov r12, rdi        ; R12 是 callee-saved！
    call other_func     ; other_func 期望 R12 不变（如果它也用了 R12...）
    ret                 ; 调用方已经把值存在 R12，我们破坏了它

; 正确：
my_func:
    push r12            ; 履行 callee-saved 义务
    mov  r12, rdi
    call other_func
    pop  r12
    ret
```

### 陷阱 2：栈未对齐导致 SSE 崩溃

```asm
; 场景：调用前额外 push 了奇数个 8 字节值
; 导致 call 时 RSP 不是 16 字节对齐
; 被调函数的编译器生成了 movaps（要求对齐）→ segfault
```

### 陷阱 3：在非叶函数中使用红区

```asm
non_leaf:
    mov [rsp-8], rdi    ; 存到红区
    call helper         ; call 压入 return addr (rsp-=8)
                        ; 现在 [rsp-8] 就是刚刚存的那个位置的下面
                        ; 而 helper 的序言可能会 sub rsp, N 继续向下覆盖
```

### 4：caller-saved 寄存器被 call 破坏

```asm
; 错误：以为 call 后 RDI 还在
my_func:
    ; RDI = 第1个参数（caller-saved）
    call helper         ; helper 可以任意修改 RDI
    mov rax, rdi        ; 此时 RDI 可能已经是 helper 的返回地址之类的

; 正确：call 前把需要的值存到 callee-saved 寄存器
my_func:
    push rbx
    mov  rbx, rdi       ; 保存到 callee-saved 的 RBX
    call helper
    mov  rax, rbx       ; 从 RBX 读回（helper 不会修改 RBX）
    pop  rbx
    ret
```

---

## 十二、实验：验证调用约定

### 实验 1：用 objdump 观察参数传递

```bash
# 在 build 目录下
cd /home/aoi/AWorkSpace/cpp_internals/build

# 查看 sum6 和 sum8 的汇编
objdump -d -M intel phase02_test | grep -A 30 "<sum6>"
objdump -d -M intel phase02_test | grep -A 30 "<sum8>"

# 查看 stack_frame_demo
objdump -d -M intel phase02_test | grep -A 30 "<stack_frame_demo>"
```

### 实验 2：编译 C++ 函数并对比

```bash
cat > /tmp/abi_test.cpp << 'EOF'
long f6(int a, int b, int c, int d, int e, int f) {
    return a+b+c+d+e+f;
}
long f8(int a, int b, int c, int d, int e, int f, int g, int h) {
    return a+b+c+d+e+f+g+h;
}
double fd(int a, double b, int c, double d) {
    return a + b + c + d;
}
EOF

g++ -O0 -S -masm=intel -o /tmp/abi_test_O0.s /tmp/abi_test.cpp
g++ -O2 -S -masm=intel -o /tmp/abi_test_O2.s /tmp/abi_test.cpp
diff /tmp/abi_test_O0.s /tmp/abi_test_O2.s
```

### 实验 3：GDB 实时观察寄存器

```bash
gdb ./phase02_test
(gdb) break sum8
(gdb) run --gtest_filter='CallingConvention.Sum8_StackArgs'
(gdb) info registers rdi rsi rdx rcx r8 r9
(gdb) x/4gx $rsp          # 查看栈上的内容（4个 8字节）
(gdb) p $rbp+16            # 第7个参数的地址
(gdb) x/d $rbp+16          # 查看第7个参数的值（应为 7）
```

### 实验 4：测量序言/尾声开销

```bash
# 对比叶函数 vs 有栈帧函数的性能
perf stat -e instructions ./phase02_test
```

### 实验 5：Godbolt 在线探索

访问 https://godbolt.org，输入以下代码，对比 `-O0` 和 `-O2` 的差异：

```c
long f(int a, int b, int c, int d, int e, int f, int g, int h) {
    return (long)(a+b+c+d+e+f+g+h);
}
```

---

## 十三、延伸阅读

- [System V AMD64 ABI 规范（官方 PDF）](https://www.uclibc.org/docs/psABI-x86_64.pdf)
- [x86 Calling Conventions (Wikipedia)](https://en.wikipedia.org/wiki/X86_calling_conventions)
- [Eli Bendersky: Stack frame layout on x86-64](https://eli.thegreenplace.net/2011/09/06/stack-frame-layout-on-x86-64)
- [What is the red zone?](https://eli.thegreenplace.net/2011/09/06/stack-frame-layout-on-x86-64#the-red-zone)
- Intel SDM Vol.1 Chapter 6 — Procedure Calls, Interrupts, and Exceptions
- [Agner Fog: Calling Conventions](https://www.agner.org/optimize/calling_conventions.pdf)
