# Phase 05 — 内存对齐与 Padding：从字节到缓存行

## 目录

1. [对齐的本质：为什么硬件需要对齐](#一对齐的本质为什么硬件需要对齐)
2. [自然对齐规则](#二自然对齐规则)
3. [编译器自动插入 Padding 的算法](#三编译器自动插入-padding-的算法)
4. [代码深度解析](#四代码深度解析)
5. [__attribute__((packed)) 的风险](#五__attribute__packed-的风险)
6. [alignas 和 alignof：C++11 标准工具](#六alignas-和-alignof：c11-标准工具)
7. [对齐与 SIMD：AVX2 的对齐要求](#七对齐与-simd：avx2-的对齐要求)
8. [内存分配器的对齐保证](#八内存分配器的对齐保证)
9. [结构体重排序优化（最小化 Padding）](#九结构体重排序优化最小化-padding)
10. [pahole：可视化结构体布局](#十pahole可视化结构体布局)
11. [编译与运行实验](#十一编译与运行实验)
12. [对齐在实践中的陷阱](#十二对齐在实践中的陷阱)
13. [总结](#十三总结)

---

## 一、对齐的本质：为什么硬件需要对齐

### 1.1 硬件层面的原因

```
内存控制器的工作方式（以 64 位系统为例）：

内存总线宽度 = 8 字节（或更多）
每次内存访问以固定大小的"字"为单位

对齐访问（4字节 int 在 4 的倍数地址）：
  地址 0x100 → 从 0x100 开始读 4 字节
  一次总线事务：✓ 高效

未对齐访问（4字节 int 在奇数地址，如 0x101）：
  需要读取 0x100~0x107（跨越两个 8 字节字）
  两次总线事务 + 合并操作：✗ 低效
```

### 1.2 不同架构的对齐要求

```
x86/x86-64（本实验平台）：
  支持未对齐访问，但有性能惩罚（1.5~3×）
  SSE 对齐加载指令（movaps）要求 16 字节对齐，否则 #GP 异常
  AVX2 的 vmovaps 要求 32 字节对齐，否则 #GP 异常

ARM（Cortex-A）：
  大多数版本支持未对齐访问（ARMv6 以上）
  但有约 2× 性能惩罚
  某些嵌入式 ARM 版本会直接触发对齐错误（Alignment Fault）

MIPS/SPARC：
  严格要求对齐，未对齐访问触发 Bus Error（SIGBUS）

结论：为了可移植性和性能，应始终遵守自然对齐规则
```

### 1.3 Cache Line 对齐的额外意义

```
除了硬件总线对齐之外，还有 cache line 对齐（64 字节）：

跨 cache line 的数据（Spanning Data）：
  ┌────── CL 0（地址 0x00~0x3F）──────┐  ┌────── CL 1（地址 0x40~0x7F）──────┐
  │...........................│ int 前2B│  │ int 后2B │...........................│
  └───────────────────────────────────┘  └────────────────────────────────────┘

访问这个 int 需要加载两个 cache line！
即使 x86 硬件支持这种访问，cache 效率也降低了
```

---

## 二、自然对齐规则

### 2.1 基本规则

```
自然对齐（Natural Alignment）：
  每种类型的变量必须从其自身大小的倍数地址开始

类型         大小    对齐要求    示例地址
char         1B      1B对齐     任意地址（0x0, 0x1, 0x2, ...）
short        2B      2B对齐     偶数地址（0x0, 0x2, 0x4, ...）
int          4B      4B对齐     4的倍数（0x0, 0x4, 0x8, ...）
long（64位）  8B      8B对齐     8的倍数（0x0, 0x8, 0x10, ...）
float        4B      4B对齐     4的倍数
double       8B      8B对齐     8的倍数
pointer      8B      8B对齐     8的倍数（x86-64）
__m128（SSE）16B     16B对齐    16的倍数
__m256（AVX）32B     32B对齐    32的倍数
```

### 2.2 结构体的对齐规则

```
结构体的对齐规则（x86-64）：
  1. 每个成员按自身大小对齐（插入必要的 padding）
  2. 结构体的 alignof = 最大成员的 alignof
  3. sizeof(struct) 是 alignof(struct) 的整数倍

验证：
  struct { char c; int i; };
  alignof = max(alignof(char), alignof(int)) = max(1, 4) = 4
  sizeof 必须是 4 的倍数
```

---

## 三、编译器自动插入 Padding 的算法

### 3.1 逐步插入 Padding

编译器按照成员声明顺序，依次分配偏移量，必要时插入 padding：

```
算法（伪代码）：
  current_offset = 0
  for each member in declaration_order:
      alignment = alignof(member.type)
      padding = (alignment - current_offset % alignment) % alignment
      member.offset = current_offset + padding
      current_offset = member.offset + sizeof(member.type)

  // 结构体末尾可能需要 tail padding
  struct_align = max(alignof(member) for all members)
  tail_padding = (struct_align - current_offset % struct_align) % struct_align
  sizeof(struct) = current_offset + tail_padding
```

### 3.2 Bad 结构体的 Padding 计算

```cpp
// alignment.cpp 第 14-22 行
struct Bad {
    char c;   // offset 0（1字节，1对齐）
              // ← 插入 3 字节 padding（使下一个 int 在 4 的倍数）
    int  i;   // offset 4（4字节，4对齐）
    char d;   // offset 8（1字节，1对齐）
              // ← 插入 3 字节 tail padding（sizeof 必须是 4 的倍数）
};
// sizeof(Bad) = 12 bytes，浪费 6 字节（50%！）
```

```
内存布局可视化：
  offset: 0    1    2    3    4    5    6    7    8    9   10   11
          ┌────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┐
          │ c  │    │    │    │  i(LSB) │   i   │ i(MSB) │ d  │    │    │    │
          └────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┘
                └── 3字节填充 ──┘                         └─ 3字节填充 ─┘
  浪费：padding 3 + tail_pad 3 = 6 字节
```

### 3.3 Good 结构体的优化布局

```cpp
// alignment.cpp 第 26-32 行
struct Good {
    int   i;  // offset 0（4字节，4对齐）
    char  c;  // offset 4（1字节，1对齐）
    char  d;  // offset 5（1字节，1对齐）
    short s;  // offset 6（2字节，2对齐，6%2=0，无需 padding）
    // 没有 tail padding（sizeof=8 已是 alignof=4 的倍数）
};
// sizeof(Good) = 8 bytes，零浪费！
```

```
内存布局可视化：
  offset: 0    1    2    3    4    5    6    7
          ┌────┬────┬────┬────┬────┬────┬────┬────┐
          │  i(LSB) │   i   │ i(MSB) │ c  │ d  │ s(LSB) │ s(MSB) │
          └────┴────┴────┴────┴────┴────┴────┴────┘
  浪费：0 字节！
```

---

## 四、代码深度解析

### 4.1 Bad 和 Good 结构体

```cpp
// alignment.cpp 第 14-32 行

struct Bad {        // sizeof = 12, 浪费 6B (50%)
    char c;         // offset 0
                    // 3B padding
    int  i;         // offset 4
    char d;         // offset 8
                    // 3B tail padding
};

struct Good {       // sizeof = 8, 浪费 0B (0%)
    int   i;        // offset 0：最大成员放前面
    char  c;        // offset 4：1字节，紧跟4字节
    char  d;        // offset 5：1字节，无需 padding
    short s;        // offset 6：2字节，6%2=0，恰好对齐
};
// 技巧：按大小从大到小排列成员 → 最小化 padding
```

### 4.2 Packed 结构体（强制取消 padding）

```cpp
// alignment.cpp 第 37-42 行
struct __attribute__((packed)) Packed {
    char c;  // offset 0
    int  i;  // offset 1 (UNALIGNED! 4字节 int 在奇数地址)
    char d;  // offset 5
    // sizeof = 6 bytes（无任何 padding）
};
```

```
Packed 内存布局：
  offset: 0    1    2    3    4    5
          ┌────┬────┬────┬────┬────┬────┐
          │ c  │i(0)│i(1)│i(2)│i(3)│ d  │
          └────┴────┴────┴────┴────┴────┘
                  ^
                  i 在地址 1（不是 4 的倍数），这是未对齐访问！

访问 Packed::i 的汇编（x86，两次总线事务）：
  movzx eax, byte [rdi+1]   ; 读字节 1
  movzx ecx, byte [rdi+2]   ; 读字节 2
  shl   ecx, 8
  or    eax, ecx
  ... （共 4 次字节访问合并成一个 int）

或者使用 x86 的未对齐移动指令：
  mov eax, DWORD PTR [rdi+1]  ; 未对齐，硬件处理跨字节边界
                               ; 但有额外延迟
```

### 4.3 CacheLine 结构体

```cpp
// alignment.cpp 第 47-51 行
struct alignas(64) CacheLine {
    int value;
    char pad[60];
    // sizeof = 64 = 1 cache line
};
// 用途：每个 CacheLine 对象独占一个 cache line
//       与 Phase04 的 PaddedCounter 作用相同
```

### 4.4 性能对比 bench 函数

```cpp
// alignment.cpp 第 58-79 行
double bench_aligned() {
    std::vector<Good> data(N);  // 8 字节/元素，对齐访问
    for (int i = 0; i < N; i++) data[i].i = i;

    volatile int sum = 0;
    auto t0 = Clock::now();
    for (int i = 0; i < N; i++) sum += data[i].i;  // 对齐读 int
    // data[i].i 在偏移 0，已对齐到 4 字节边界
    auto t1 = Clock::now();
    return ms(t1-t0).count();
}

double bench_unaligned() {
    std::vector<Packed> data(N);  // 6 字节/元素，i 未对齐
    for (int i = 0; i < N; i++) data[i].i = i;

    volatile int sum = 0;
    auto t0 = Clock::now();
    for (int i = 0; i < N; i++) sum += data[i].i;  // 未对齐读 int
    // data[i].i 在偏移 1，跨字节边界！
    auto t1 = Clock::now();
    return ms(t1-t0).count();
}
```

性能差距的来源：
1. 未对齐访问本身的额外延迟（x86 硬件处理，~1.5~2×）
2. 不规则的步长（6字节 vs 8字节），使硬件预取器难以预测
3. 更多的 cache line 跨越（每个 Packed 元素可能跨越 cache line 边界）

---

## 五、`__attribute__((packed))` 的风险

### 5.1 性能风险

```cpp
struct __attribute__((packed)) NetworkHeader {
    uint8_t  version;    // offset 0
    uint32_t src_ip;     // offset 1（未对齐！）
    uint32_t dst_ip;     // offset 5（未对齐！）
    uint16_t src_port;   // offset 9（未对齐！）
    uint16_t dst_port;   // offset 11（未对齐！）
};

// 读取 src_ip 的性能：
//   x86：硬件支持未对齐，但约慢 1.5~3×
//   ARM：可能有约 2× 惩罚，或触发对齐异常（视 CPU 型号）
//   MIPS/SPARC：直接 SIGBUS！
```

### 5.2 原子操作失效

```cpp
// 危险：未对齐的原子操作
struct __attribute__((packed)) Danger {
    char padding;
    std::atomic<int> counter;  // offset 1，未对齐！
};

Danger d;
d.counter++;  // 未对义行为（UB）！
              // x86：可能崩溃或丧失原子性
              // std::atomic 要求自然对齐
```

C++标准规定：`std::atomic<T>` 的 `is_lock_free()` 仅在对齐时为 true；未对齐时为 UB。

### 5.3 SIMD 指令崩溃

```cpp
struct __attribute__((packed)) Vec4 {
    float x, y, z, w;  // offset: 0, 4, 8, 12 → OK
};
// 虽然 Vec4 内部字段对齐，但 Vec4 对象本身对齐=1（packed）
// 所以 Vec4 数组中的对象可能从任意地址开始

Vec4 arr[100];
// arr[1].x 可能在地址 1（如果 sizeof(Vec4)=16 但 alignof=1）

__m128 v = _mm_load_ps(&arr[0].x);   // 要求 16 字节对齐
// 如果 arr 未对齐 → #GP 异常（程序崩溃）！

// 安全写法：
__m128 v = _mm_loadu_ps(&arr[0].x);  // 未对齐加载，功能正确，稍慢
```

### 5.4 何时合理使用 packed

```
合理使用场景：
1. 网络协议头（需要与外部协议精确匹配字节布局）
2. 文件格式解析（二进制文件布局固定）
3. 嵌入式系统内存映射寄存器（硬件定义的布局）
4. 磁盘序列化（减少存储空间）

使用注意：
- 不要对 packed 结构体的字段取地址，可能导致未对齐指针
- 不要对 packed 字段使用原子操作
- 不要将 packed 字段传给需要对齐参数的函数（如 SIMD）
- 访问后用 memcpy 代替直接赋值（portable 未对齐访问）

// 可移植的未对齐访问（通过 memcpy）：
int read_unaligned_int(const void* ptr) {
    int val;
    memcpy(&val, ptr, sizeof(int));  // 编译器知道如何优化
    return val;
}
```

---

## 六、alignas 和 alignof：C++11 标准工具

### 6.1 alignof：查询对齐要求

```cpp
// alignof 运算符：返回类型的对齐要求（字节数）
static_assert(alignof(char)   == 1);
static_assert(alignof(int)    == 4);
static_assert(alignof(double) == 8);
static_assert(alignof(void*)  == 8);  // x86-64

// 结构体的 alignof = 最大成员的 alignof
struct S { char c; int i; };
static_assert(alignof(S) == 4);  // alignof(int) = 4

// 查询数组的对齐（与元素相同）
static_assert(alignof(int[10]) == alignof(int));  // = 4
```

### 6.2 alignas：指定对齐要求

```cpp
// alignas(N)：要求变量/类型至少以 N 字节对齐

// 变量对齐
alignas(64) int x;         // x 在 64 的倍数地址
alignas(32) float arr[8];  // arr 从 32 的倍数地址开始（AVX2 最优）

// 结构体对齐
struct alignas(64) CacheAligned {
    int value;
    char pad[60];
};
// alignof(CacheAligned) == 64

// 类型别名对齐
using AlignedFloat4 alignas(16) = float;  // C++11
```

### 6.3 std::aligned_storage（C++11，已在 C++23 deprecated）

```cpp
// 为特定大小和对齐的类型提供原始存储
#include <type_traits>

// 16字节对齐的 128 字节存储
std::aligned_storage<128, 16>::type buf;

// 用法：placement new
new(&buf) SomeType();
SomeType* p = reinterpret_cast<SomeType*>(&buf);
```

### 6.4 C++17 的 hardware_destructive_interference_size

```cpp
#include <new>

// 防止 false sharing 的最小填充大小
const size_t CL_SIZE = std::hardware_destructive_interference_size;
// 通常 = 64（大多数 x86 CPU）

// 防止 false sharing 的最优共享大小（同一 cache line 内共享）
const size_t HCS = std::hardware_constructive_interference_size;
// 通常 = 64

struct alignas(CL_SIZE) ThreadLocal {
    long counter;
    char _pad[CL_SIZE - sizeof(long)];
};
```

---

## 七、对齐与 SIMD：AVX2 的对齐要求

### 7.1 SSE/AVX 的对齐要求

| 指令集 | 寄存器宽度 | 对齐加载指令 | 对齐要求 | 未对齐指令 |
|--------|----------|-----------|---------|---------|
| SSE | 128 bit (16B) | movaps | 16B 对齐 | movups |
| SSE2 | 128 bit (16B) | movdqa | 16B 对齐 | movdqu |
| AVX | 256 bit (32B) | vmovaps | 32B 对齐 | vmovups |
| AVX2 | 256 bit (32B) | vmovdqa | 32B 对齐 | vmovdqu |
| AVX-512 | 512 bit (64B) | vmovaps (zmm) | 64B 对齐 | vmovups |

### 7.2 对齐 vs 未对齐指令的性能差距

```
历史情况（Sandy Bridge 以前）：
  movaps（对齐）：延迟 N cycles
  movups（未对齐）：延迟 N+4 cycles（约 30% 慢）

现代处理器（Haswell/Zen 以后）：
  movaps 和 movups 性能几乎相同（对齐时）
  movups 在未对齐时仍有小幅惩罚（~1.2×）

实践建议：
  - 热循环中的数组：使用 alignas(32) 保证 AVX2 对齐，使用 vmovaps
  - 一般代码：用 movups 更安全，性能损失可忽略
  - 关键：数据的起始地址对齐，而非仅仅自然对齐
```

### 7.3 代码示例：对齐数组的 AVX2

```cpp
#include <immintrin.h>

// 确保数组 32 字节对齐（AVX2 最优）
alignas(32) float a[1024];
alignas(32) float b[1024];
alignas(32) float result[1024];

// AVX2 向量加法（8个 float 并行）
void add_avx2(const float* a, const float* b, float* c, int n) {
    int i = 0;
    for (; i + 7 < n; i += 8) {
        __m256 va = _mm256_load_ps(a + i);    // 对齐加载（需 32B 对齐）
        __m256 vb = _mm256_load_ps(b + i);    // 对齐加载
        __m256 vc = _mm256_add_ps(va, vb);    // 并行加法
        _mm256_store_ps(c + i, vc);           // 对齐存储
    }
    // 处理余数（未对齐）
    for (; i < n; i++) c[i] = a[i] + b[i];
}
```

### 7.4 动态分配的对齐内存

```cpp
// C++17 std::aligned_alloc
float* arr = static_cast<float*>(
    std::aligned_alloc(32, n * sizeof(float))  // 32字节对齐
);
// 注意：n * sizeof(float) 必须是 32 的倍数，否则 UB

// POSIX posix_memalign（跨平台）
float* arr;
posix_memalign(reinterpret_cast<void**>(&arr), 32, n * sizeof(float));

// 必须用 free() 释放（不是 delete[]）
free(arr);

// C++ new with alignment (C++17)
float* arr = new(std::align_val_t{32}) float[n];
delete[](std::align_val_t{32}, arr);

// 容器：使用自定义分配器
template<typename T, size_t Alignment>
struct AlignedAllocator { /* ... */ };
std::vector<float, AlignedAllocator<float, 32>> aligned_vec(n);
```

---

## 八、内存分配器的对齐保证

### 8.1 malloc/new 的标准保证

```
标准保证（C/C++）：
  malloc 返回的内存对齐到 max_align_t（通常 16 字节在 x86-64）
  new/new[] 保证对齐到 alignof(T)（C++17 前是 max_align_t）

C++17 改进：
  operator new(size_t) 要求返回至少 __STDCPP_DEFAULT_NEW_ALIGNMENT__ 对齐
  通常是 16 字节

  over-aligned types（alignof > __STDCPP_DEFAULT_NEW_ALIGNMENT__）：
  需要 operator new(size_t, align_val_t)（C++17 引入）
```

### 8.2 std::vector 与对齐

```cpp
// std::vector<float> 的内存分配：
std::vector<float> v(16);
// 内部使用 malloc 或 operator new，保证 8/16 字节对齐
// 对于 AVX2（需要 32 字节对齐），可能不够！

// 安全做法：确保 vector 数据 32 字节对齐
// C++11 自定义分配器：
template<typename T>
struct Aligned32Allocator {
    using value_type = T;
    T* allocate(size_t n) {
        void* p;
        if (posix_memalign(&p, 32, n * sizeof(T)) != 0) throw std::bad_alloc{};
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) { free(p); }
};
std::vector<float, Aligned32Allocator<float>> aligned_v(16);
// aligned_v.data() 保证 32 字节对齐
```

---

## 九、结构体重排序优化（最小化 Padding）

### 9.1 排序原则

```
最小化 Padding 的通用原则：
  按成员大小从大到小排列 → 每个成员的自然对齐需求递减
  → 前面的大成员不需要 padding（已对齐），
  → 后面的小成员填充前面大成员的"零头"

具体规则：
  1. 先放所有 double/int64（8字节对齐成员）
  2. 然后放所有 int/float（4字节对齐成员）
  3. 然后放所有 short（2字节对齐成员）
  4. 最后放所有 char（1字节，无对齐需求）
```

### 9.2 重排序示例

```cpp
// 糟糕的布局（按字母顺序定义）
struct BadLayout {
    bool   flag1;     // 1B, offset 0
    // 7B padding
    double data;      // 8B, offset 8
    char   flag2;     // 1B, offset 16
    // 3B padding
    int    count;     // 4B, offset 20
    char   name[3];   // 3B, offset 24
    // 1B padding（sizeof 必须是 8 的倍数）
};
// sizeof = 32，浪费 12B（37.5%）

// 优化后的布局（大→小）
struct GoodLayout {
    double data;      // 8B, offset 0
    int    count;     // 4B, offset 8
    char   flag1;     // 1B, offset 12
    char   flag2;     // 1B, offset 13
    char   name[3];   // 3B, offset 14
    // 1B padding
};
// sizeof = 24，浪费 1B（4.2%）
// 节省了 8B（节省 25% 内存）
```

### 9.3 使用工具自动检测

```bash
# 选项 1：pahole（最直观）
sudo apt install pahole
g++ -g -c alignment.cpp -o alignment.o
pahole alignment.o

# pahole 输出示例：
# struct Bad {
#     char c;                   /*     0     1 */
#     /* XXX 3 bytes hole, try to pack */
#     int  i;                   /*     4     4 */
#     char d;                   /*     8     1 */
#     /* size: 12, cachelines: 1 */
#     /* padding: 3 */
#     /* last cacheline: 12 bytes */
# };

# 选项 2：offsetof 运行时检查
#include <cstddef>
printf("sizeof(Bad) = %zu\n", sizeof(Bad));
printf("offsetof(c) = %zu\n", offsetof(Bad, c));
printf("offsetof(i) = %zu\n", offsetof(Bad, i));
printf("offsetof(d) = %zu\n", offsetof(Bad, d));
```

---

## 十、pahole：可视化结构体布局

### 10.1 安装与基本使用

```bash
# 安装
sudo apt install pahole   # Ubuntu/Debian
sudo dnf install dwarves  # Fedora/RHEL

# 编译时包含调试信息
g++ -g -O0 phase05_alignment/alignment.cpp -o alignment_demo

# 查看所有结构体
pahole alignment_demo

# 只查看特定结构体
pahole -C Bad alignment_demo
pahole -C Good alignment_demo
```

### 10.2 输出解读

```
pahole alignment_demo 的示例输出：

struct Bad {
    char c;              /*     0     1 */

    /* XXX 3 bytes hole, try to pack */

    int i;               /*     4     4 */
    char d;              /*     8     1 */

    /* size: 12, cachelines: 1, members: 3 */
    /* sum members: 6, holes: 1, sum holes: 3 */
    /* padding: 3 */
    /* last cacheline: 12 bytes */
};

字段说明：
  /*     0     1 */   → 偏移 0，大小 1 字节
  holes: 1             → 1 个空洞（hole）
  sum holes: 3         → 空洞总计 3 字节
  padding: 3           → 末尾填充 3 字节
  size: 12             → sizeof(Bad) = 12

struct Good {
    int i;               /*     0     4 */
    char c;              /*     4     1 */
    char d;              /*     5     1 */
    short s;             /*     6     2 */

    /* size: 8, cachelines: 1, members: 4 */
    /* sum members: 8, holes: 0, sum holes: 0 */
    /* last cacheline: 8 bytes */
};
// 完美！sum holes = 0，无填充
```

---

## 十一、编译与运行实验

### 11.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase05_alignment -j$(nproc)
```

直接编译：

```bash
g++ -O2 -std=c++17 \
    phase05_alignment/alignment.cpp \
    -o alignment_demo
```

### 11.2 运行与预期输出

```bash
./alignment_demo
```

预期输出：

```
=== Struct Layout Demo ===
sizeof(Bad)      = 12 bytes
  offsetof(c)=0, offsetof(i)=4, offsetof(d)=8
  Wasted bytes: 6

sizeof(Good)     =  8 bytes
  offsetof(i)=0, offsetof(c)=4, offsetof(d)=5, offsetof(s)=6
  Wasted bytes: 0

sizeof(Packed)   =  6 bytes (packed, no padding)
  offsetof(i)=1  <-- UNALIGNED (i is at odd address!)

sizeof(CacheLine)= 64 bytes (padded to 64 = 1 cache line)

=== Access Speed (10000000 reads) ===
Aligned   access: 12.34 ms
Unaligned access: 24.71 ms (packed struct)
Slowdown: 2.0x

Key takeaways:
  1. Reorder struct members largest-to-smallest to minimize padding
  2. __attribute__((packed)) saves memory but hurts performance
  3. alignas(64) for per-thread data prevents false sharing
  4. Use pahole to visualize struct padding: pahole ./alignment_demo
```

### 11.3 查看对齐属性

```bash
# 查看编译器对各结构体的理解
g++ -O0 -g -std=c++17 phase05_alignment/alignment.cpp -o alignment_debug

# 用 readelf 查看 DWARF 调试信息中的结构体布局
readelf -wi alignment_debug | grep -A 20 "struct Bad"

# 或使用 GDB
gdb alignment_debug
(gdb) ptype /o Bad   # /o 显示偏移量
# type = struct Bad {
#   /*      0      |      1 */ char c;
# /* XXX  3-byte hole       */
#   /*      4      |      4 */ int i;
#   /*      8      |      1 */ char d;
# /* XXX  3-byte padding    */
#   /* total size (bytes):  12 */
# }
```

---

## 十二、对齐在实践中的陷阱

### 12.1 继承时的对齐问题

```cpp
struct Base {
    char b;   // sizeof = 1, alignof = 1
};

struct Derived : Base {
    int i;    // alignof = 4
    // 编译器在 b 和 i 之间插入 3 字节 padding
};
// sizeof(Derived) = 8（1 + 3 padding + 4）

// 危险：
struct BadDerived : Base {
    // 以为 sizeof(Base) = 1，所以 i 在偏移 1 处
    // 实际：i 在偏移 4（编译器强制对齐）
    int i;
};
// sizeof(BadDerived) = 8，而不是你以为的 5
```

### 12.2 位域（Bit Fields）的对齐

```cpp
struct Flags {
    unsigned int a : 1;   // 1 位
    unsigned int b : 3;   // 3 位
    unsigned int c : 12;  // 12 位
    // 合计：16 位 = 2 字节
    // 但 sizeof 可能是 4（按 unsigned int 对齐）
};
// sizeof(Flags) 依赖实现，通常 = 4
```

### 12.3 跨平台的对齐差异

```cpp
// 以下类型在不同平台上大小不同：
sizeof(long)：  x86-64 Linux = 8, x64 Windows = 4, x86 = 4
sizeof(void*):  64位 = 8, 32位 = 4

// 使用 stdint.h 的固定大小类型：
#include <cstdint>
int32_t i;    // 永远是 4 字节
int64_t l;    // 永远是 8 字节
```

### 12.4 alignas 过度对齐的问题

```cpp
// 过度对齐（alignas 值比 sizeof 大很多）导致内存浪费
struct alignas(4096) HugePaddedInt {  // 4096字节对齐，只存 4字节
    int value;
    // 4092 字节浪费！
};
// 只在确实需要页对齐（如 mmap）或设备寄存器访问时使用这么大的对齐
```

---

## 十三、总结

### 13.1 对齐规则速查

```
类型对齐（自然对齐）：
  alignof(T) = sizeof(T)（基本类型）
  alignof(struct) = max(alignof(members))

Padding 插入规则：
  每个成员的 offset 必须是其 alignof 的倍数
  sizeof(struct) 必须是 alignof(struct) 的倍数

最小化 Padding：
  按大小从大到小排列成员（大成员在前）

强制最小化（packed）：
  __attribute__((packed)) / #pragma pack(1)
  代价：性能损失 1.5~3×，原子操作 UB，SIMD 崩溃风险
```

### 13.2 对齐工具总结

| 工具/语法 | 用途 | 平台 |
|---------|------|------|
| `alignof(T)` | 查询类型的对齐要求 | C++11 标准 |
| `alignas(N)` | 指定变量/类型的对齐 | C++11 标准 |
| `__attribute__((packed))` | 禁用 padding | GCC/Clang |
| `#pragma pack(N)` | 设置最大对齐 | MSVC/GCC/Clang |
| `offsetof(T, member)` | 查询成员偏移量 | C/C++ 标准 |
| `pahole` | 可视化结构体 padding | Linux 工具 |
| `gdb ptype /o` | GDB 中查看结构体布局 | 调试工具 |

### 13.3 实践检查清单

```
□ 结构体成员按大小从大到小排列？
□ 频繁分配的大型结构体：用 pahole 验证无意外 padding？
□ 多线程写入的数据：alignas(64) 防 false sharing？
□ SIMD 操作的数组：alignas(32) 保证 AVX2 对齐？
□ 使用了 packed？确认性能影响和平台兼容性？
□ 网络/文件 struct：确认 packed 后的 portability？
```

---

*上一章：[Phase 04 — False Sharing 假共享](../phase04_false_sharing/README.md)*
*下一章：[Phase 06 — 分支预测优化](../phase06_branch_prediction/README.md)*
