# Phase 01 — mmap 可执行内存与最简 JIT

## 概述

本 Phase 是 JIT 编译的"Hello World"：使用 `mmap` 分配可写内存，手工写入 x86-64 机器码字节，再用 `mprotect` 将其改为可执行，最后通过函数指针调用。掌握这套流程是理解所有 JIT 编译器（V8、LLVM JIT、LuaJIT）的基础。

---

## 1. 为什么需要可执行内存

现代操作系统强制执行 **NX（No-Execute）/ DEP（Data Execution Prevention）**：

```
普通内存（malloc/mmap 默认）：PROT_READ | PROT_WRITE，不可执行
代码段（.text）：              PROT_READ | PROT_EXEC，不可写

JIT 编译器需要在运行时生成并执行机器码，必须主动申请可执行内存
```

---

## 2. W^X 安全策略与实现流程

**W^X**（Write XOR Execute）：内存页不能同时可写和可执行。

```mermaid
flowchart TD
    A["mmap(NULL, size,<br/>PROT_READ|PROT_WRITE,<br/>MAP_PRIVATE|MAP_ANONYMOUS)"]
    B["向内存写入机器码字节<br/>emit(0xB8) emit_u32(42) emit(0xC3)"]
    C["mprotect(ptr, size,<br/>PROT_READ|PROT_EXEC)<br/>移除写权限，赋予执行权限"]
    D["(fn_t)buf.ptr()<br/>转换为函数指针"]
    E["fn()<br/>执行 JIT 代码"]

    A --> B --> C --> D --> E

    style A fill:#3498db,color:#fff
    style B fill:#f39c12,color:#fff
    style C fill:#2ecc71,color:#fff
    style D fill:#9b59b6,color:#fff
    style E fill:#e74c3c,color:#fff
```

遵循 W^X 的关键：**先写后改权限**，两个阶段不重叠。

---

## 3. mmap 系统调用参数详解

```cpp
void* mmap(
    void*  addr,   // NULL = 让内核选择地址
    size_t length, // 映射长度（内核自动按页对齐，通常 4KB 倍数）
    int    prot,   // 内存保护标志（见下表）
    int    flags,  // 映射类型标志（见下表）
    int    fd,     // 文件描述符（匿名映射传 -1）
    off_t  offset  // 文件偏移（匿名映射传 0）
);
// 返回: 映射地址；失败返回 MAP_FAILED = (void*)-1
```

**prot 标志：**

| 标志 | 值 | 含义 |
|------|-----|------|
| `PROT_NONE` | 0x0 | 不可访问（guard page 使用） |
| `PROT_READ` | 0x1 | 可读 |
| `PROT_WRITE` | 0x2 | 可写 |
| `PROT_EXEC` | 0x4 | 可执行 |

**flags 标志：**

| 标志 | 含义 |
|------|------|
| `MAP_PRIVATE` | 私有映射，写时复制（COW），修改不影响其他进程 |
| `MAP_SHARED` | 共享映射，修改对所有映射此文件的进程可见 |
| `MAP_ANONYMOUS` | 匿名映射，不关联文件，内容初始化为 0 |
| `MAP_FIXED` | 强制使用指定地址（危险，可能覆盖已有映射） |

JIT 使用：`PROT_READ|PROT_WRITE` + `MAP_PRIVATE|MAP_ANONYMOUS`

---

## 4. 机器码示例详解

### 4.1 返回常量 42

```
目标: int fn() { return 42; }

汇编:
  mov eax, 42    ; System V AMD64 ABI: eax/rax 是整数返回寄存器
  ret            ; 返回调用者

机器码字节:
  B8             ; mov eax, imm32 的操作码（B8 + rd，rd=0 表示 eax）
  2A 00 00 00    ; 42 的 32 位小端表示（0x0000002A）
  C3             ; ret

JIT 代码:
  buf.emit(0xB8);        // mov eax, imm32
  buf.emit_u32(42);      // 立即数 42
  buf.emit(0xC3);        // ret
```

### 4.2 两数相加

```
目标: int add(int a, int b) { return a + b; }

System V AMD64 ABI:
  第 1 个整数参数 → edi
  第 2 个整数参数 → esi
  整数返回值     ← eax

汇编:
  mov eax, edi   ; eax = a
  add eax, esi   ; eax += b
  ret

机器码字节:
  89 F8          ; mov eax, edi
                 ; 89 = MOV r/m32, r32
                 ; F8 = ModRM: mod=11(寄存器), reg=7(edi), rm=0(eax)
  01 F0          ; add eax, esi
                 ; 01 = ADD r/m32, r32
                 ; F0 = ModRM: mod=11, reg=6(esi), rm=0(eax)
  C3             ; ret
```

### 4.3 两数相乘（imul）

```
目标: int mul(int a, int b) { return a * b; }

汇编:
  mov eax, edi     ; eax = a
  imul eax, esi    ; eax = a * b（有符号整数乘法）
  ret

机器码字节:
  89 F8           ; mov eax, edi
  0F AF C6        ; imul eax, esi
                  ; 0F AF = IMUL r32, r/m32（双字节操作码）
                  ; C6 = ModRM: mod=11, reg=0(eax), rm=6(esi)
  C3              ; ret
```

---

## 5. JitBuffer 类设计

```cpp
class JitBuffer {
    void*  mem_ = nullptr;  // 映射的内存起始地址
    size_t size_;           // 映射大小
    size_t pos_ = 0;        // 当前写入位置（字节游标）

public:
    // 写入单字节
    void emit(uint8_t byte) {
        ((uint8_t*)mem_)[pos_++] = byte;
    }

    // 写入 32 位立即数（小端序）
    void emit_u32(uint32_t v) {
        for (int i = 0; i < 4; i++) emit((v >> (i*8)) & 0xFF);
    }

    // 写入 64 位立即数（小端序）
    void emit_u64(uint64_t v) {
        for (int i = 0; i < 8; i++) emit((v >> (i*8)) & 0xFF);
    }

    // 写完后改为可执行（W^X：不能同时写和执行）
    bool make_executable() {
        return mprotect(mem_, size_, PROT_READ | PROT_EXEC) == 0;
    }
};
```

---

## 6. System V AMD64 调用约定（复习）

JIT 生成的函数必须遵循调用约定，否则调用者无法正确传参/接收结果：

```
整数/指针参数寄存器（前 6 个）: rdi, rsi, rdx, rcx, r8, r9
浮点参数寄存器:                 xmm0 - xmm7
整数/指针返回值:                 rax
浮点返回值:                      xmm0

被调用者保存（Callee-saved）:    rbx, rbp, r12, r13, r14, r15
调用者保存（Caller-saved）:     rax, rcx, rdx, rsi, rdi, r8, r9, r10, r11

栈对齐要求: call 指令之前 RSP 必须 16 字节对齐
           （call 压入返回地址后 RSP 变为 16n-8，即 8 字节对齐）
```

---

## 7. 指令缓存一致性

### 7.1 x86-64 的保证

Intel/AMD 处理器硬件保证自修改代码一致性：写入内存后，处理器保证后续取指令看到最新内容。x86-64 上 `mprotect` 后直接调用是安全的。

### 7.2 跨平台注意事项

在 ARM/AArch64 等弱序架构上，指令缓存和数据缓存是分离的，写入数据缓存后需要显式刷新指令缓存：

```cpp
// 可移植写法（x86 上是 no-op，ARM 上会执行 cache flush 指令）
__builtin___clear_cache((char*)mem, (char*)mem + size);
```

---

## 8. 小端序字节顺序

x86-64 是小端序（Little-Endian），多字节立即数的最低有效字节存储在低地址：

```
42 = 0x0000002A

大端序（Big-Endian）:    00 00 00 2A  （高字节在低地址）
小端序（Little-Endian）: 2A 00 00 00  （低字节在低地址）← x86 使用此格式

emit_u32(42):
  emit(0x2A)  ← 最低字节先写
  emit(0x00)
  emit(0x00)
  emit(0x00)  ← 最高字节后写
```

---

## 9. x86-64 常用机器码速查

| 汇编指令 | 机器码（十六进制） | 说明 |
|---------|-----------------|------|
| `mov eax, imm32` | `B8 [imm32 LE]` | 32 位立即数 → eax |
| `mov rax, imm64` | `48 B8 [imm64 LE]` | 64 位立即数 → rax（REX.W 前缀） |
| `mov eax, edi` | `89 F8` | edi → eax |
| `mov eax, esi` | `89 F0` | esi → eax |
| `add eax, esi` | `01 F0` | eax += esi |
| `add eax, edi` | `01 F8` | eax += edi |
| `imul eax, esi` | `0F AF C6` | eax *= esi（有符号） |
| `imul eax, edi` | `0F AF C7` | eax *= edi（有符号） |
| `push rax` | `50` | rax 压栈 |
| `pop rax` | `58` | 弹栈 → rax |
| `push rbp` | `55` | rbp 压栈 |
| `pop rbp` | `5D` | 弹栈 → rbp |
| `mov rbp, rsp` | `48 89 E5` | rsp → rbp（建立栈帧） |
| `ret` | `C3` | 返回 |
| `nop` | `90` | 空操作 |
| `xor eax, eax` | `31 C0` | eax = 0 |
| `int3` | `CC` | 断点（调试用） |

---

## 10. 常见陷阱

### 陷阱 1：忘记 make_executable()

```cpp
JitBuffer buf;
buf.emit(0xB8); buf.emit_u32(42); buf.emit(0xC3);
// 忘记调用 make_executable()！
fn_t fn = (fn_t)buf.ptr();
fn();  // SIGSEGV：内存不可执行（PROT_EXEC 未设置）
```

### 陷阱 2：在 make_executable() 后继续写入

```cpp
buf.make_executable();
buf.emit(0x90);  // SIGSEGV：内存已移除 PROT_WRITE，不可写
// 需要先 make_writable()，再写，再 make_executable()
```

### 陷阱 3：函数指针类型不匹配

```cpp
// 生成了接受两个 int 参数的函数
typedef int (*fn_t)();   // 错误！声明为无参数
fn_t fn = (fn_t)buf.ptr();
fn();  // edi/esi 未被调用者设置，读取的是随机值
```

### 陷阱 4：忘记检查 mmap 失败

```cpp
// 错误
void* mem = mmap(...);
if (mem == NULL) ...  // 错！失败返回 MAP_FAILED = (void*)-1

// 正确
if (mem == MAP_FAILED) ...
```

---

## 11. 关键规则汇总

| 规则 | 说明 |
|------|------|
| W^X 原则 | 不能同时 PROT_WRITE 和 PROT_EXEC |
| 先写后改权限 | mmap(RW) → emit 代码 → mprotect(RX) |
| 函数指针类型必须匹配 | 参数/返回值类型决定寄存器使用约定 |
| x86-64 小端序 | 立即数最低字节先写 |
| `MAP_FAILED` 不是 NULL | 必须与 `(void*)-1` 比较 |
| `__builtin___clear_cache` | 跨平台 icache 一致性（x86 上 no-op） |
| 4096 字节对齐 | mprotect 作用于完整页面，映射大小建议是页面大小的倍数 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase01_mmap_exec/test_jit_hello
# 预期输出:
# [==========] Running 3 tests from 1 test suite.
# JIT return42() = 42  ✓
# JIT add(3,4)=7, add(10,-3)=7  ✓
# [  PASSED  ] 3 tests.
```
