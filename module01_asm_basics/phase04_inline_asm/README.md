# Phase 04 — GCC 内联汇编

> **核心问题**：如何在 C++ 代码中精确地插入汇编指令，同时与编译器优化框架和谐共存？
> 内联汇编是高性能编程、系统编程、无锁数据结构的核心工具。

---

## 一、为什么需要内联汇编？

C/C++ 覆盖了大多数场景，但有些底层操作只能通过汇编完成：

| 需求 | 无法用纯 C++ 表达 | 内联汇编解决方案 |
|------|-----------------|----------------|
| 精确计时 | `clock()` 太慢且有系统调用开销 | `rdtsc` 指令直接读 TSC |
| CPU 特性查询 | 无标准接口 | `cpuid` 指令 |
| 原子 CAS | C++11 `atomic` 可用但有开销 | `lock cmpxchg` |
| 位扫描（最低位 1 的位置）| `__builtin_ctz` 可用但不跨平台 | `bsf` 指令 |
| 内存屏障精确控制 | C++11 `memory_order` 不够精细 | `mfence`/`lfence`/`sfence` |
| 编译器屏障 | `volatile` 语义不精确 | `asm volatile("" ::: "memory")` |

---

## 二、GCC 内联汇编语法

### 2.1 基本结构

```cpp
asm volatile (
    "汇编指令模板"           // 1. 汇编代码（字符串）
    : 输出约束列表           // 2. 输出操作数
    : 输入约束列表           // 3. 输入操作数
    : clobber 列表           // 4. 被破坏的寄存器/内存
);
```

每个部分用冒号分隔，可以省略后面的部分（但不能省略中间的）：

```cpp
asm volatile ("指令");                           // 最简形式
asm volatile ("指令" : : : "clobber");          // 无输入输出，只有 clobber
asm volatile ("指令" : "=r"(out) : "r"(in));   // 有输入输出
```

### 2.2 `volatile` 的作用

```cpp
// 没有 volatile：编译器可能认为没有副作用而删除这条语句（尤其是结果未使用时）
asm ("nop");

// 加 volatile：告诉编译器"这条语句有副作用，不能优化删除"
asm volatile ("nop");

// 规则：除非你确定不需要，否则总是加 volatile
```

### 2.3 约束字符完整速查

```
输出约束（必须以 = 或 + 开头）:
  "=r"   写入任意通用寄存器（编译器选择）
  "=m"   写入内存位置
  "=a"   写入 RAX/EAX/AX/AL（取决于操作数大小）
  "=b"   写入 RBX
  "=c"   写入 RCX
  "=d"   写入 RDX
  "=S"   写入 RSI
  "=D"   写入 RDI
  "=@ccX" 将条件码 X 写入布尔变量（X = z/nz/e/ne/l/g等）
  "+r"   读写：操作数既是输入也是输出（同一个寄存器）
  "&r"   early clobber：输出在所有输入读取完之前就会被写入

输入约束:
  "r"    任意通用寄存器
  "m"    内存操作数
  "i"    立即数（编译期常量）
  "n"    数字立即数
  "a"    必须用 RAX（如 div 指令的操作数）
  "0"    与第0个输出操作数使用同一个寄存器（通常用于 +r 的替代）
  [name] 命名操作数（与模板中的 %[name] 对应）

clobber 列表:
  "rax", "rbx", "rcx" 等     声明会修改该寄存器
  "memory"                   声明会读写内存（编译器屏障效果）
  "cc"                       声明会修改 EFLAGS
```

### 2.4 操作数引用语法

```cpp
int x, y, result;
asm volatile (
    "add %[b], %[a]"      // %[name] 按名引用
    : [a] "+r"(result)    // 命名输出 [a]
    : [b] "r"(y)          // 命名输入 [b]
    :
);

// 等价写法（按位置引用）:
asm volatile (
    "add %1, %0"          // %0=第0个输出，%1=第1个输入
    : "+r"(result)
    : "r"(y)
    :
);
```

---

## 三、RDTSC / RDTSCP 精确计时

### 3.1 TSC 原理

**TSC（Time Stamp Counter）** 是 CPU 内部的 64-bit 计数器：
- 从 CPU 启动开始以固定频率递增（通常等于 CPU 基础频率）
- 读取只需 1 条指令，延迟约 20-40 个 CPU 周期
- 比 `clock_gettime()` 快约 **100 倍**（后者有系统调用开销）

### 3.2 RDTSC vs RDTSCP

| 指令 | 串行化 | 速度 | 适用场景 |
|------|--------|------|---------|
| `rdtsc` | 否（乱序执行可能移动它）| 快 | 粗略计时，允许一点偏差 |
| `rdtscp` | 部分（等前面的指令完成）| 稍慢 | 精确计时段的开始/结束 |
| `cpuid; rdtsc` | 完全（cpuid 是序列化指令）| 慢 | 最精确，常用于计时段开始 |

### 3.3 精确计时的标准模式

```cpp
inline uint64_t rdtsc() {
    uint32_t lo, hi;
    asm volatile (
        "rdtsc"
        : "=a"(lo),   // EDX:EAX → hi:lo
          "=d"(hi)    // RDTSC 硬件约定：结果放在 EDX:EAX
        :
        :             // 注意：a 和 d 已在输出中，无需额外 clobber
    );
    return ((uint64_t)hi << 32) | lo;
}

inline uint64_t rdtscp(uint32_t* cpu_id = nullptr) {
    uint32_t lo, hi, aux;
    asm volatile (
        "rdtscp"
        : "=a"(lo), "=d"(hi),
          "=c"(aux)    // RDTSCP 还会把处理器ID写入 ECX（IA32_TSC_AUX）
        :
        :
    );
    if (cpu_id) *cpu_id = aux;
    return ((uint64_t)hi << 32) | lo;
}

// 标准精确计时模式:
void benchmark() {
    // 开始计时：用 cpuid 串行化（阻止 CPU 乱序提前执行 rdtsc）
    asm volatile ("cpuid" : : : "eax", "ebx", "ecx", "edx");
    uint64_t start = rdtsc();

    // ... 被测代码 ...

    // 结束计时：用 rdtscp（等待被测代码全部完成）
    uint64_t end = rdtscp();
    uint64_t cycles = end - start;
}
```

### 3.4 TSC 的陷阱

| 陷阱 | 原因 | 解决方案 |
|------|------|---------|
| 多核不同步 | 不同 CPU 核心的 TSC 可能不一样 | 用 `rdtscp` 读取处理器ID，固定到一个核 |
| CPU 频率变化 | 节能模式下 TSC 与挂钟时间偏差 | 使用"恒定 TSC"（constant_tsc，现代CPU均支持）|
| 虚拟机偏差 | Hypervisor 可能修改 TSC | 在物理机上测试 |
| 乱序执行 | rdtsc 可能被乱序到测量区域外 | 用 cpuid 或 lfence 序列化 |

---

## 四、CPUID — 查询 CPU 信息

### 4.1 CPUID 指令

```
输入:  EAX = leaf（功能号），ECX = subleaf（子功能号）
输出:  EAX, EBX, ECX, EDX（内容取决于 leaf）
副作用：修改 EAX, EBX, ECX, EDX，是完全串行化指令
```

```cpp
struct CpuidResult { uint32_t eax, ebx, ecx, edx; };

inline CpuidResult cpuid(uint32_t leaf, uint32_t subleaf = 0) {
    CpuidResult r;
    asm volatile (
        "cpuid"
        : "=a"(r.eax), "=b"(r.ebx),
          "=c"(r.ecx), "=d"(r.edx)
        : "a"(leaf), "c"(subleaf)
        : // ebx 等已在输出中，无需额外声明
    );
    return r;
}
```

### 4.2 常用 CPUID Leaf

| Leaf | 用途 | 关键输出 |
|------|------|---------|
| 0 | 最大 leaf 号 + 厂商字符串 | EBX:EDX:ECX = "GenuineIntel" 或 "AuthenticAMD" |
| 1 | 处理器特性 | EDX/ECX 中的特性标志位 |
| 7, ECX=0 | 扩展特性 | EBX bit29 = SHA，ECX bit5 = AVX-512 等 |
| 0x80000002-4 | 处理器品牌字符串 | 完整 CPU 名称 |

---

## 五、CAS 原子操作 — `lock cmpxchg`

### 5.1 CAS 语义

Compare-And-Swap（比较并交换）是无锁编程的基础原语：

```
原子操作：
  if (*ptr == expected) {
      *ptr = desired;
      return true;
  } else {
      expected = *ptr;  // 更新 expected 为实际值
      return false;
  }
```

关键：上面的"读取-比较-写入"三步操作必须**原子地**完成，中间不能被其他线程打断。

### 5.2 x86 实现

x86 提供 `cmpxchg` 指令：

```
指令: lock cmpxchg [mem], desired

隐含操作数:
  EAX = expected（输入时提供，操作失败时输出实际值）

操作:
  if ([mem] == EAX) {
      [mem] = desired;
      ZF = 1;
  } else {
      EAX = [mem];
      ZF = 0;
  }

lock 前缀：
  确保整个 cmpxchg 操作期间总线被锁定（原子性保证）
```

```cpp
inline bool atomic_cas(int* ptr, int expected, int desired) {
    bool success;
    asm volatile (
        "lock cmpxchg %[desired], %[mem]"
        : "=@ccz"(success),    // 输出ZF标志到 success（ZF=1表示交换成功）
          [mem] "+m"(*ptr),    // 内存操作数（可能被修改）
          "=a"(expected)       // EAX 可能被更新为实际值（交换失败时）
        : [desired] "r"(desired),
          "a"(expected)        // 输入：EAX = expected
        : "memory"             // 完整的内存屏障
    );
    return success;
}
```

### 5.3 `"=@ccz"` 约束解析

`@cc` 约束是 GCC 扩展，允许直接从条件码（EFLAGS）生成布尔值：

```
"=@ccz"  → ZF 标志（Zero Flag）→ 1 if result is zero, 0 otherwise
"=@ccnz" → !ZF
"=@cce"  → ZF（equal，与 ccz 相同）
"=@ccl"  → SF!=OF（less than，有符号）
"=@ccg"  → ZF=0 且 SF=OF（greater than，有符号）
```

### 5.4 CAS 应用：无锁自旋锁

```cpp
// 使用 CAS 实现简单的自旋锁
class SpinLock {
    int lock_ = 0;  // 0=未锁定, 1=已锁定
public:
    void lock() {
        while (!atomic_cas(&lock_, 0, 1)) {
            // 自旋等待（可加入 pause 指令减少超线程开销）
            asm volatile ("pause");  // x86 的 spin-wait hint
        }
    }
    void unlock() {
        lock_ = 0;  // 简单写入即可（x86 store 本身有序）
    }
};
```

---

## 六、位扫描指令：BSF / BSR

### 6.1 BSF（Bit Scan Forward）— 最低位 1 的位置

```
指令: bsf dst, src
操作: dst = 最低位 1 的位置（0-based）
特殊: 如果 src == 0，结果未定义，ZF=1
```

```cpp
inline int bit_scan_forward(uint32_t x) {
    int result;
    asm volatile (
        "bsf %[src], %[dst]"
        : [dst] "=r"(result)
        : [src] "r"(x)
        :
    );
    return result;
}
// 示例:
// bsf(0b00001100) = 2  （最低位1在第2位）
// bsf(0b10000000) = 7
// bsf(1) = 0
```

### 6.2 BSR（Bit Scan Reverse）— 最高位 1 的位置

```
指令: bsr dst, src
操作: dst = 最高位 1 的位置（0-based，即 floor(log2(x))）
特殊: 如果 src == 0，结果未定义，ZF=1
```

### 6.3 等价 GCC Builtin（更可移植）

| 内联汇编 | GCC Builtin | 说明 |
|---------|-------------|------|
| `bsf` | `__builtin_ctz(x)` | Count Trailing Zeros |
| `bsr` | `31 - __builtin_clz(x)` | Bit Length - 1 |
| `popcnt` | `__builtin_popcount(x)` | Population Count |

GCC builtin 在非 x86 平台会生成等价的代码，更可移植；但内联汇编可以精确控制。

---

## 七、POPCNT — 人口统计

```
指令: popcnt dst, src
操作: dst = src 中 1 的个数（Hamming weight / popcount）
需要: SSE4.2 CPU 特性支持（2008年后的CPU基本都有）
```

```cpp
inline int popcount(uint64_t x) {
    uint64_t result;
    asm volatile (
        "popcnt %[src], %[dst]"
        : [dst] "=r"(result)
        : [src] "r"(x)
        :
    );
    return (int)result;
}
// 示例:
// popcount(0xFF) = 8
// popcount(0xAAAAAAAAAAAAAAAA) = 32  （01010101...模式，每字节4个1）
```

性能对比（1,000,000 次调用）：
- 循环移位实现：约 30-50 倍慢于 popcnt
- 查表实现：约 3-5 倍慢于 popcnt
- `popcnt` 指令：1 个 CPU 周期

---

## 八、内存屏障

### 8.1 为什么需要内存屏障？

现代 CPU 和编译器都会对指令进行重排以提高性能。在单线程程序中这完全安全，但在多线程场景下会产生问题：

```cpp
// 线程1
int data = 42;
flag = 1;       // 编译器/CPU 可能把这行提前到 data=42 之前！

// 线程2
while (!flag) {}
use(data);      // 可能读到 data=0，因为顺序被重排
```

内存屏障强制确保屏障前后的内存操作不被重排。

### 8.2 三种屏障的区别

| 屏障 | 指令 | 阻止的重排 | 用途 |
|------|------|-----------|------|
| Load fence | `lfence` | load 之间的重排（load-load）| 读操作的顺序保证 |
| Store fence | `sfence` | store 之间的重排（store-store）| 写操作的顺序保证 |
| Full fence | `mfence` | 所有重排（load-load, store-store, load-store, store-load）| 最强保证 |
| 编译器屏障 | `asm volatile("" ::: "memory")` | 只阻止**编译器**重排，不影响 CPU | 轻量级，防止编译器优化越界 |

### 8.3 代码实现

```cpp
// 编译器屏障：只影响编译器，零运行时开销
inline void compiler_barrier() {
    asm volatile ("" ::: "memory");
    // "memory" clobber 的作用：
    // 1. 告诉编译器所有可达内存都可能被修改
    // 2. 编译器不能将屏障前的 store 延迟到屏障后
    // 3. 编译器不能将屏障后的 load 提前到屏障前
    // 注意：不阻止 CPU 乱序执行
}

// 完整内存屏障：阻止 CPU 和编译器的所有重排
inline void full_memory_barrier() {
    asm volatile ("mfence" ::: "memory");
    // mfence = 等待所有 load 和 store 完成后再继续
    // 也是编译器屏障（因为有 "memory" clobber）
}

// Load fence：只排序 load 操作
inline void load_fence() {
    asm volatile ("lfence" ::: "memory");
}

// Store fence：只排序 store 操作（NT store 必须用 sfence）
inline void store_fence() {
    asm volatile ("sfence" ::: "memory");
}
```

### 8.4 x86 的内存模型特殊性

x86 本身是**强一致性内存模型（TSO = Total Store Order）**，相比 ARM/PowerPC 限制更多：

| 重排类型 | x86 是否允许 | ARM 是否允许 |
|---------|-------------|------------|
| load-load 重排 | 否 | 是 |
| store-store 重排 | 否 | 是 |
| load-store 重排 | 否 | 是 |
| store-load 重排 | **是** | 是 |

结论：x86 上大多数情况只需要**编译器屏障**就够了（CPU 硬件保证大多数顺序）；
`mfence` 只有在防止 store-load 重排或 Non-Temporal Store 场景才必要。

### 8.5 C++11 原子操作与屏障的关系

```cpp
// C++11 的 memory_order 最终映射到汇编屏障:
std::atomic<int> x;

x.store(1, std::memory_order_relaxed);    // mov [x], 1（无屏障）
x.store(1, std::memory_order_release);   // mov [x], 1（编译器屏障，x86 store已有acquire语义）
x.store(1, std::memory_order_seq_cst);   // mfence + mov（或 xchg [x], 1）

x.load(std::memory_order_relaxed);       // mov eax, [x]
x.load(std::memory_order_acquire);       // mov eax, [x]（x86 load已有acquire语义）
x.load(std::memory_order_seq_cst);       // mov eax, [x] + （可能加屏障）
```

---

## 九、`asm volatile` 的 early clobber（`&`）

### 9.1 什么是 early clobber？

```cpp
// 错误：不加 & 时，编译器可能让 output 和 input 共用同一寄存器
asm volatile (
    "mov %[src], %[tmp]\n"
    "add %[tmp], %[dst]"
    : [dst] "=r"(dst), [tmp] "=r"(tmp)  // 两个输出
    : [src] "r"(src)
);
// 问题：编译器可能让 [tmp] 和 [src] 共用同一寄存器
// 因为在它看来，output 在所有 input 读取完后才被写
// 但这里 [tmp] 在 [src] 还在使用时就被写了！

// 正确：用 & 标记 early clobber
asm volatile (
    "mov %[src], %[tmp]\n"
    "add %[tmp], %[dst]"
    : [dst] "=r"(dst), [tmp] "&r"(tmp)  // & 表示"这个输出在所有输入读取前就被写了"
    : [src] "r"(src)
);
```

---

## 十、关键规则速记

```
┌──────────────────────────────────────────────────────────────┐
│  内联汇编语法                                                 │
│  asm volatile("指令" : 输出 : 输入 : clobber)               │
│                                                              │
│  约束前缀                                                     │
│  = 只写（输出）   + 读写（输入+输出）   & early clobber      │
│                                                              │
│  常用约束                                                     │
│  "r" 任意寄存器   "m" 内存   "i" 立即数                     │
│  "a" RAX  "b" RBX  "c" RCX  "d" RDX  "S" RSI  "D" RDI     │
│  "=@ccz" ZF标志位  "=@cce" ZF（equal）                      │
│                                                              │
│  clobber 特殊值                                              │
│  "memory" 内存屏障（告知编译器所有内存可能变化）               │
│  "cc"     修改了标志寄存器 EFLAGS                            │
│                                                              │
│  计时                                                         │
│  rdtsc: EDX:EAX，快但不串行化                               │
│  rdtscp: EDX:EAX + ECX(处理器ID)，部分串行化                │
│                                                              │
│  内存屏障                                                     │
│  编译器屏障: asm volatile("" ::: "memory")                  │
│  mfence: 全屏障  lfence: load屏障  sfence: store屏障        │
└──────────────────────────────────────────────────────────────┘
```

---

## 十一、常见陷阱

### 陷阱 1：忘记 `volatile` 导致代码被删除

```cpp
// 错误：编译器发现 result 未被使用，可能删除整个 asm
uint64_t result;
asm ("rdtsc" : "=a"(result) : : "edx");
// 注意 result 被分配但结果不用

// 正确：加 volatile
asm volatile ("rdtsc" : "=a"(result) : : "edx");
```

### 陷阱 2：clobber 声明不完整

```cpp
// cpuid 会修改 EAX/EBX/ECX/EDX 所有四个寄存器
// 如果某些不在输出约束中，必须加入 clobber 列表
asm volatile (
    "cpuid"
    : "=a"(eax)      // 只收集 EAX
    : "a"(leaf)
    : "ebx", "ecx", "edx"  // 必须声明 EBX/ECX/EDX 被破坏！
);
// 如果不声明，编译器可能在这三个寄存器里存放了局部变量，然后被 cpuid 覆盖
```

### 陷阱 3：AT&T vs Intel 语法混淆

```cpp
// GCC 内联汇编默认是 AT&T 语法（源在左，目的在右，有%前缀）
asm ("movl %1, %0" : "=r"(dst) : "r"(src));  // AT&T: src→dst

// 切换到 Intel 语法（目的在左）
asm (".intel_syntax noprefix\n"
     "mov %[dst], %[src]\n"
     ".att_syntax prefix\n"  // 切换回来！
     : [dst] "=r"(dst) : [src] "r"(src) :);
```

### 4：`lock` 前缀与内存约束

```cpp
// lock cmpxchg 必须用 "+m" 而不是 "m"
// 因为它会修改内存
// 错误：
asm volatile ("lock cmpxchg %[d], %[m]"
    : "=@ccz"(ok), [m] "m"(*ptr), ...);  // "m" 只读

// 正确：
asm volatile ("lock cmpxchg %[d], %[m]"
    : "=@ccz"(ok), [m] "+m"(*ptr), ...);  // "+m" 读写
```

---

## 十二、实验

### 实验 1：RDTSC 精度验证

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase04_test --gtest_filter='InlineAsm.Rdtsc'

# 测量 RDTSC 本身的开销
cat > /tmp/tsc_overhead.cpp << 'EOF'
#include <cstdint>
#include <cstdio>

inline uint64_t rdtsc() {
    uint32_t lo, hi;
    asm volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

int main() {
    const int N = 1000000;
    uint64_t sum = 0;
    for (int i = 0; i < N; i++) {
        uint64_t t1 = rdtsc();
        uint64_t t2 = rdtsc();
        sum += t2 - t1;
    }
    printf("rdtsc overhead: ~%llu cycles\n", sum / N);
}
EOF
g++ -O2 -o /tmp/tsc_overhead /tmp/tsc_overhead.cpp && /tmp/tsc_overhead
```

### 实验 2：CPUID 解码 CPU 品牌名

```bash
cat > /tmp/brand.cpp << 'EOF'
#include <cstdint>
#include <cstdio>
#include <cstring>

struct CpuidResult { uint32_t eax, ebx, ecx, edx; };
CpuidResult cpuid(uint32_t leaf, uint32_t sub = 0) {
    CpuidResult r;
    asm volatile("cpuid" : "=a"(r.eax), "=b"(r.ebx), "=c"(r.ecx), "=d"(r.edx)
                         : "a"(leaf), "c"(sub) :);
    return r;
}

int main() {
    char brand[64] = {};
    for (int i = 0; i < 3; i++) {
        auto r = cpuid(0x80000002 + i);
        memcpy(brand + i*16 + 0,  &r.eax, 4);
        memcpy(brand + i*16 + 4,  &r.ebx, 4);
        memcpy(brand + i*16 + 8,  &r.ecx, 4);
        memcpy(brand + i*16 + 12, &r.edx, 4);
    }
    printf("CPU: %s\n", brand);
}
EOF
g++ -O2 -o /tmp/brand /tmp/brand.cpp && /tmp/brand
```

### 实验 3：观察 CAS 的汇编输出

```bash
g++ -O2 -S -masm=intel -o /tmp/cas.s \
    /home/aoi/AWorkSpace/cpp_internals/module01_asm_basics/phase04_inline_asm/inline_asm.hpp
# 或编译 test.cpp 并 objdump
g++ -O2 -c /home/aoi/AWorkSpace/cpp_internals/module01_asm_basics/phase04_inline_asm/test.cpp \
    -o /tmp/phase04.o
objdump -d -M intel /tmp/phase04.o | grep -A 10 "cmpxchg"
```

### 实验 4：内存屏障 vs 无屏障性能对比

```bash
cat > /tmp/barrier_bench.cpp << 'EOF'
#include <cstdint>
#include <cstdio>
#include <chrono>

inline uint64_t rdtsc() {
    uint32_t lo, hi;
    asm volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

int main() {
    const int N = 10000000;
    volatile int x = 0;

    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) { x = i; }
    auto t1 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) { x = i; asm volatile("" ::: "memory"); }
    auto t2 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) { x = i; asm volatile("mfence" ::: "memory"); }
    auto t3 = std::chrono::high_resolution_clock::now();

    using ns = std::chrono::duration<double, std::nano>;
    printf("no barrier:       %.2f ns\n", ns(t1-t0).count()/N);
    printf("compiler barrier: %.2f ns\n", ns(t2-t1).count()/N);
    printf("mfence:           %.2f ns\n", ns(t3-t2).count()/N);
}
EOF
g++ -O2 -o /tmp/barrier_bench /tmp/barrier_bench.cpp && /tmp/barrier_bench
```

---

## 十三、延伸阅读

- [GCC Inline Assembly HOWTO](https://www.ibiblio.org/gferg/ldp/GCC-Inline-Assembly-HOWTO.html) — 经典入门文档
- [GCC 官方：Extended Asm](https://gcc.gnu.org/onlinedocs/gcc/Extended-Asm.html) — 约束语法完整参考
- [Intel SDM Vol.2: RDTSC, CPUID, CMPXCHG 指令详解](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)
- [Memory Ordering at Compile Time and Runtime](https://preshing.com/20120625/memory-ordering-at-compile-time/)（Jeff Preshing 系列）
- [Herb Sutter: atomic Weapons](https://herbsutter.com/2013/02/11/atomic-weapons-the-c-memory-model-and-modern-hardware/)（CppCon 2012）
- [Agner Fog: Instruction Tables](https://www.agner.org/optimize/instruction_tables.pdf) — 各指令的延迟/吞吐量数据
