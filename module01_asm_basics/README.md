# 模块 01 — 汇编基础

> 理解 C++ 程序在 CPU 眼中的样子。

---

## 模块简介

本模块是整个课程的地基。学完之后，你应当能够：

- 读懂编译器生成的 x86-64 汇编，理解每条指令的含义
- 知道 C++ 的 `if`/`for`/`switch`/虚函数在汇编层面如何展开
- 理解 System V AMD64 ABI：参数如何传递、栈帧如何构造
- 用 GCC inline assembly 调用特殊 CPU 指令（rdtsc、cpuid、lock cmpxchg）
- 手写汇编实现 `strlen`/`memcpy`/`memset`，并与 libc 对比性能

---

## 汇编与 CPU 执行流水线

```mermaid
graph LR
    subgraph "C++ 源码"
        CPP["int sum = a + b;\nif (sum > 0) ..."]
    end

    subgraph "汇编指令"
        ASM["mov eax, [rbp-4]\nadd eax, [rbp-8]\ncmp eax, 0\njg  .positive"]
    end

    subgraph "CPU 前端"
        FETCH["取指\nFetch"]
        DECODE["解码\nDecode"]
        FETCH --> DECODE
    end

    subgraph "CPU 后端 (乱序执行)"
        DISPATCH["派发\nDispatch"]
        EX1["执行单元 ALU"]
        EX2["执行单元 AGU\n地址计算"]
        EX3["执行单元 BRU\n分支预测"]
        ROB["重排序缓冲\nROB"]
        DISPATCH --> EX1 & EX2 & EX3
        EX1 & EX2 & EX3 --> ROB
    end

    subgraph "内存层级"
        L1["L1 Cache\n~4 cycles"]
        L2["L2 Cache\n~12 cycles"]
        L3["L3 Cache\n~40 cycles"]
        RAM["DRAM\n~200 cycles"]
        L1 --> L2 --> L3 --> RAM
    end

    CPP -->|"g++ -S -masm=intel"| ASM
    ASM --> FETCH
    DECODE --> DISPATCH
    EX2 <-->|"load/store"| L1
```

**关键洞察：**
- 一条 `mov eax, [rbp-8]` 看起来简单，但可能因 L1 miss 变成 200 cycle 的延迟
- CPU 乱序执行意味着指令不按写的顺序运行，但汇编知识帮你理解 memory barrier 为何必要
- 分支预测失败代价约 15 cycle，这是 `cmov` 无分支技术的价值所在

---

## 五个 Phase 概览

### Phase 01 — 寄存器、指令集、寻址模式

**文件**：`phase01_registers/basics.s`、`phase01_registers/test.cpp`
**详细文档**：[phase01_registers/README.md](phase01_registers/README.md)

**学什么：**
- x86-64 的 16 个通用寄存器（RAX/RBX/.../R15）及其子寄存器视图
- RFLAGS 标志寄存器：ZF、SF、CF、OF 的含义
- 五种寻址模式：立即数、寄存器、直接内存、间接、SIB（Base+Index*Scale+Disp）
- Intel 语法 vs AT&T 语法的区别（本项目全用 Intel）
- 常用指令分类：数据传送、算术、逻辑/位操作、跳转

**关键实验：**
- `add_two`：最简单的函数，理解参数寄存器和返回值寄存器
- `max3`：用 `cmov` 实现无分支最大值，对比有分支版本
- `loop_sum`：循环的汇编结构，`xor eax, eax` 清零技巧
- `factorial`：递归调用，理解 callee-saved 寄存器的必要性

---

### Phase 02 — 调用约定 / 栈帧 / ABI

**文件**：`phase02_calling_convention/abi_demo.s`、`phase02_calling_convention/test.cpp`
**详细文档**：[phase02_calling_convention/README.md](phase02_calling_convention/README.md)

**学什么：**
- System V AMD64 ABI：整数参数顺序（RDI/RSI/RDX/RCX/R8/R9），第 7+ 个参数压栈
- Caller-saved vs Callee-saved 寄存器的区别和意义
- 标准函数序言（push rbp / mov rbp,rsp / sub rsp,N）和尾声（leave / ret）
- 16 字节栈对齐要求：为什么 SSE 指令需要对齐
- Red zone：叶函数可以免费使用 `[rsp-128]` ~ `[rsp-1]` 的 128 字节
- 浮点参数通过 XMM0-XMM7 传递，结构体参数传递的分类规则

**关键实验：**
- `sum6`：验证前 6 个参数全在寄存器中，函数体无序言
- `sum8`：观察第 7、8 个参数从 `[rbp+16]` / `[rbp+24]` 读取
- `stack_frame_demo`：完整的序言/尾声，局部变量在 `[rbp-N]`
- `red_zone_demo`：无序言的叶函数，直接使用 `[rsp-8]` 等

---

### Phase 03 — C++ 构造映射到汇编

**文件**：`phase03_cpp_to_asm/mappings.cpp`、`phase03_cpp_to_asm/verify.cpp`
**详细文档**：[phase03_cpp_to_asm/README.md](phase03_cpp_to_asm/README.md)

**学什么：**

| C++ 构造 | 汇编展开 |
|---------|---------|
| `if (x > 0)` | `cmp edi, 0` + `jle .else` |
| `for (int i=0; i<n; i++)` | `xor ecx,ecx` + `.loop: inc ecx; cmp ecx,esi; jl .loop` |
| `switch (d)` (密集 case) | `lea` 跳转表地址 + `jmp [table + rdi*8]` |
| `struct Point3D` 字段访问 | `movss xmm0, [rdi+0]`（字段偏移直接编码） |
| `virtual` 函数调用 | `mov rax, [rdi]`（加载 vtable 指针）+ `call [rax+offset]` |
| `inline` 函数 | 调用点直接展开，无 `call` 指令 |

**关键洞察**：虚函数调用 = 两次内存访问（vtable 指针 + 函数指针）+ 一次间接跳转，相当于读两次内存才能知道调什么函数。

---

### Phase 04 — GCC Inline Assembly

**文件**：`phase04_inline_asm/inline_asm.hpp`、`phase04_inline_asm/test.cpp`
**详细文档**：[phase04_inline_asm/README.md](phase04_inline_asm/README.md)

**学什么：**
- GCC inline asm 语法：`asm volatile("指令" : 输出 : 输入 : clobbered)`
- 约束字符：`"r"`（通用寄存器）、`"m"`（内存）、`"a"`（RAX）、`"=r"`（写输出）
- `"memory"` clobber 的含义：告诉编译器所有内存可能改变（编译器 barrier）
- `"=@ccz"` 等条件码约束，直接捕获 FLAGS 寄存器到布尔变量

**实现的低级操作：**

| 函数 | 指令 | 用途 |
|------|------|------|
| `rdtsc()` | `RDTSC` | 读 CPU 时间戳计数器，高精度计时 |
| `rdtscp()` | `RDTSCP` | 串行化版本，测量时更精确 |
| `cpuid()` | `CPUID` | 查询 CPU 特性（是否支持 AVX2 等）|
| `atomic_cas()` | `lock cmpxchg` | CAS 原子操作，lock-free 基础 |
| `bit_scan_forward()` | `BSF` | 找最低位的 1 |
| `popcount()` | `POPCNT` | 统计 1 的个数（单指令，比循环快）|
| `compiler_barrier()` | `asm("" ::: "memory")` | 阻止编译器重排 |
| `full_memory_barrier()` | `MFENCE` | 阻止 CPU 乱序执行 |

---

### Phase 05 — libc 热路径手写汇编

**文件**：`phase05_libc_hotpaths/mylibc.s`、`phase05_libc_hotpaths/bench.cpp`
**详细文档**：[phase05_libc_hotpaths/README.md](phase05_libc_hotpaths/README.md)

**学什么：**
- 手写 `strlen`、`memcpy`、`memset`、`strcmp` 的汇编实现
- 利用 `rep movsb`/`rep stosb` 批量操作（ERMSB 硬件加速）
- 理解真实 libc 为何比朴素实现快（SIMD、循环展开、对齐优化、ifunc 动态分发）
- SWAR 技术：用 `((x - 0x0101...) & ~x & 0x8080...)` 一次检测 8 字节中是否含零字节
- 用 `bench.cpp` 进行 benchmark，对比手写实现与 libc 的性能差距

**实际意义**：理解 libc 热路径之后，才能理解为什么 `memcpy` 100MB 只要 20ms，以及在什么情况下自己实现能打败它。

---

## 快速参考：x86-64 常用指令

### 数据传送

```asm
mov  rax, rbx          ; rax = rbx（寄存器到寄存器）
mov  rax, [rbp-8]      ; rax = *(rbp-8)（内存加载）
mov  [rbp-8], rax      ; *(rbp-8) = rax（内存存储）
lea  rax, [rbp-8]      ; rax = rbp-8（地址计算，不访存）
movzx rax, al          ; 零扩展：uint64_t(al)
movsx rax, eax         ; 符号扩展：int64_t(int32_t(eax))
xchg rax, rbx          ; 原子交换
```

### 算术

```asm
add  rax, rbx          ; rax += rbx
sub  rax, rbx          ; rax -= rbx
imul rax, rbx          ; rax *= rbx（有符号）
imul rax, rbx, 7       ; rax = rbx * 7（三操作数形式）
idiv rcx               ; rdx:rax / rcx，商→rax，余数→rdx
inc  rax               ; rax++
dec  rax               ; rax--
neg  rax               ; rax = -rax
```

### 逻辑与位操作

```asm
and  rax, rbx          ; rax &= rbx
or   rax, rbx          ; rax |= rbx
xor  rax, rax          ; rax = 0（比 mov rax,0 更快，更短）
not  rax               ; rax = ~rax
shl  rax, 3            ; rax <<= 3（左移 = 乘以 8）
shr  rax, 3            ; rax >>= 3（逻辑右移，填 0）
sar  rax, 3            ; rax >>= 3（算术右移，保留符号位）
bsf  rax, rbx          ; rax = 最低位 1 的位置
popcnt rax, rbx        ; rax = popcount(rbx)
```

### 比较与跳转

```asm
cmp  rax, rbx          ; 计算 rax-rbx，设置 RFLAGS（结果不保存）
test rax, rax          ; 计算 rax&rax，设置 RFLAGS（检测是否为零）
jmp  label             ; 无条件跳转
je   label             ; ZF=1（equal）
jne  label             ; ZF=0（not equal）
jl   label             ; SF≠OF（有符号 less）
jg   label             ; ZF=0 且 SF=OF（有符号 greater）
jb   label             ; CF=1（无符号 below）
ja   label             ; CF=0 且 ZF=0（无符号 above）
cmovl rax, rbx         ; if SF≠OF: rax = rbx（无分支条件赋值）
```

### 调用与栈

```asm
call func              ; push rip; jmp func
ret                    ; pop rip; jmp rip
push rax               ; rsp -= 8; [rsp] = rax
pop  rax               ; rax = [rsp]; rsp += 8
leave                  ; mov rsp, rbp; pop rbp（函数尾声）
```

### RFLAGS 速查

| 标志 | 位 | 含义 | 何时置 1 |
|------|-----|------|---------|
| CF | 0 | 进位 | 无符号溢出 |
| ZF | 6 | 零 | 结果为 0 |
| SF | 7 | 符号 | 结果为负 |
| OF | 11 | 溢出 | 有符号溢出 |

---

## System V AMD64 ABI 速查

### 整数/指针参数寄存器

```
第 1 个参数 → RDI
第 2 个参数 → RSI
第 3 个参数 → RDX
第 4 个参数 → RCX
第 5 个参数 → R8
第 6 个参数 → R9
第 7+ 个参数 → 栈（从右向左压入，调用方负责）

浮点参数   → XMM0–XMM7
返回值     → RAX（整数/指针），XMM0（浮点）
```

### Caller-saved vs Callee-saved

| 类别 | 寄存器 | 规则 |
|------|--------|------|
| Caller-saved | RAX, RCX, RDX, RSI, RDI, R8–R11 | 函数调用后可能被覆盖；如需保留，调用前自行 push |
| Callee-saved | RBX, RBP, R12–R15 | 函数若使用，必须在入口 push、出口 pop 还原 |

---

## 学习工作流

```
读 README → 读源码注释 → 构建运行 → objdump 反汇编 → 修改代码 → 再次验证
```

**具体步骤：**

```bash
# 1. 构建 Debug 版本（无优化，汇编最直观）
CXX=g++-10 CC=gcc-10 cmake -B build_debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build_debug --target phase01_test

# 2. 运行测试，确认功能正确
./build_debug/module01_asm_basics/phase01_registers/phase01_test

# 3. 反汇编，查看函数汇编
objdump -d -M intel ./build_debug/module01_asm_basics/phase01_registers/phase01_test \
    | grep -A 20 "<add_two>"

# 4. 构建 Release 版本，观察编译器优化
CXX=g++-10 CC=gcc-10 cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target phase01_test
objdump -d -M intel ./build/module01_asm_basics/phase01_registers/phase01_test \
    | grep -A 20 "<add_two>"

# 5. 对比 Debug 和 Release 的汇编差异

# 6. 修改源码（如改变循环结构），观察汇编变化

# 7. 用 godbolt.org 在线验证，方便对比不同优化级别
```

**关键原则**：每次看到一段 C++，先预测汇编是什么，再用 objdump 验证。误差越来越小，说明直觉在建立。

---

## 工具命令速查

### 生成汇编文件

```bash
# Intel 语法，O2 优化
g++-10 -O2 -S -masm=intel foo.cpp -o foo_O2.s

# Intel 语法，无优化（初学推荐）
g++-10 -O0 -S -masm=intel foo.cpp -o foo_O0.s

# 查看指定函数（用 c++filt 还原 mangled 名字）
g++-10 -O2 -S -masm=intel foo.cpp -o - | grep -A 30 "add_two:"
```

### objdump 反汇编

```bash
# 反汇编可执行文件
objdump -d -M intel ./phase01_test

# 只看某函数（grep 过滤）
objdump -d -M intel ./phase01_test | grep -A 30 "<loop_sum>"

# 同时显示源码（需 -g 编译）
objdump -d -M intel -S ./phase01_test

# 反汇编 .o 文件（查看单个翻译单元）
g++-10 -c -O2 basics.s -o basics.o
objdump -d -M intel basics.o
```

### as / ld — 直接汇编和链接

```bash
# 汇编 .s 文件为 .o
as --64 basics.s -o basics.o

# 或用 gcc 驱动（更方便，自动处理依赖）
g++-10 -c basics.s -o basics.o

# 链接生成可执行文件
g++-10 basics.o test.o -o phase01_test
```

### gdb 汇编调试

```bash
gdb ./phase01_test

# 进入 gdb 后：
(gdb) break add_two          # 在函数入口设断点
(gdb) run                    # 运行到断点
(gdb) layout asm             # 切换汇编视图
(gdb) layout regs            # 添加寄存器视图
(gdb) si                     # 逐指令执行
(gdb) info registers         # 查看所有寄存器当前值
(gdb) x/5i $rip              # 查看当前位置后 5 条指令
(gdb) print $rax             # 查看 RAX 值
(gdb) x/4xw $rsp             # 查看栈顶 4 个 32-bit 字
```

---

## 与其他模块的关联

学完本模块后，汇编知识将在以下地方直接发挥作用：

| 后续模块 | 如何用到汇编基础 |
|---------|---------------|
| **模块 02（C++ 代价）** | 用 objdump 验证虚函数调用、移动语义、异常的实际汇编代价 |
| **模块 03（缓存）** | 理解为什么顺序访问（`[rdi + rcx*4]`）比随机访问快，缓存行 64 字节的意义 |
| **模块 04（SIMD）** | SSE/AVX 指令（`movaps`、`vaddps` 等）是汇编指令，直接在本模块基础上扩展 |
| **模块 05（编译链接）** | 理解 ELF 中的 `.text` section 就是机器码，`objdump` 正是本模块工具的延伸 |
| **模块 06（OS 接口）** | syscall 用汇编指令 `syscall` 触发，传参方式与函数调用约定类似（但用 RAX 传系统调用号）|
| **模块 07（JIT）** | JIT 就是在运行时生成汇编机器码，直接写入可执行内存页然后跳转执行 |

---

## 常见问题

**Q：为什么写 `EAX` 会清零 `RAX` 的高 32 位，但写 `AX` 不会？**

这是 x86-64 的设计规则：写 32-bit 寄存器（EAX/EBX/...）时，CPU 自动将对应 64-bit 寄存器的高 32 位清零。这样做是为了避免旧代码的"脏数据"带来问题。但写 16-bit 或 8-bit 子寄存器时，高位保持不变（历史遗留）。

**Q：`xor eax, eax` 为什么比 `mov eax, 0` 更常见？**

在现代 CPU 上两者性能相同，但 `xor eax, eax` 编码更短（2 字节 vs 5 字节），同时 CPU 能识别 `xor reg, reg` 是清零操作（zero idiom），在重命名阶段不需要读取旧值，可以减少依赖链延迟。

**Q：`test rax, rax` 和 `cmp rax, 0` 有什么区别？**

效果相同（都设置 ZF 以表示是否为零），但 `test` 编码更短，不产生借位（不影响 CF），是检测寄存器是否为零的惯用法。

**Q：为什么栈向低地址增长？**

历史设计决策，最初是为了让栈和堆从地址空间两端向中间增长，充分利用内存。现在已经是不可更改的 ABI 约定。
