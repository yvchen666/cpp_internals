# Phase 07 — 软件预取：主动隐藏内存延迟

## 目录

1. [为什么需要软件预取](#一为什么需要软件预取)
2. [硬件预取器的工作原理与局限](#二硬件预取器的工作原理与局限)
3. [软件预取的指令与接口](#三软件预取的指令与接口)
4. [预取提示：T0/T1/T2/NTA 的区别](#四预取提示t0t1t2nta-的区别)
5. [预取距离的选择](#五预取距离的选择)
6. [代码深度解析：链表遍历的预取](#六代码深度解析链表遍历的预取)
7. [各场景的预取策略](#七各场景的预取策略)
8. [NT（Non-Temporal）存储：绕过缓存](#八ntnon-temporal存储绕过缓存)
9. [编译与运行实验](#九编译与运行实验)
10. [perf 分析预取效果](#十perf-分析预取效果)
11. [预取的副作用与注意事项](#十一预取的副作用与注意事项)
12. [总结](#十二总结)

---

## 一、为什么需要软件预取

### 1.1 内存延迟的隐藏

```
内存访问延迟（DRAM）：~65 ns ≈ 200 cycles（3 GHz CPU）

如果每次内存访问都需要等待 200 cycles：
  程序效率 = 有用计算时间 / (有用计算时间 + 等待时间)

  假设：处理一个节点需要 5 cycles，内存加载需要 200 cycles
  效率 = 5 / (5 + 200) = 2.4%！

解决思路：让 DRAM 访问与计算并行
  → 在访问节点 N 时，提前发出节点 N+K 的内存请求
  → CPU 处理节点 N（5 cycles）的同时，节点 N+K 的数据从 DRAM 流向 L1
  → 到达节点 N+K 时，数据已经就绪
  → 效率接近 100%（延迟被完全隐藏）
```

### 1.2 硬件预取的局限

```
硬件预取器可以自动处理的模式：
  ✓ 连续访问：arr[0], arr[1], arr[2], ...（stride prefetcher）
  ✓ 固定步长：arr[0], arr[8], arr[16], ...（stride prefetcher）
  ✓ 相邻 cache line：访问 CL N 时自动预取 CL N+1

硬件预取器无法处理的模式：
  ✗ 链表遍历：next = node->next（依赖当前数据）
  ✗ 树遍历：child = node->children[i]（依赖当前数据）
  ✗ 间接数组：arr[index_arr[i]]（索引在另一个数组）
  ✗ 哈希表查找：随机散布的 bucket
  ✗ B+ 树：下一层节点地址在当前节点数据中
```

---

## 二、硬件预取器的工作原理与局限

### 2.1 流式预取器（Stride Prefetcher）

```
原理：检测相邻两次内存访问的步长（stride），预测下一个访问地址

历史记录（Steam Detector）：
  访问序列：0x100, 0x108, 0x110, 0x118, ...
  检测到步长 = 8 字节（每次 +8）
  预取：0x120, 0x128, 0x130, ..., 0x1F0（提前多个 cache line）

效果：
  顺序数组遍历：硬件预取几乎完美，软件预取无明显额外收益
  固定步长（如 AoS 结构体）：取决于步长大小
    步长 ≤ 4096B：硬件可预测
    步长 > 4096B（或不规律）：硬件失效
```

### 2.2 指针追踪的硬件预取困境

```
链表遍历：
  p = head          → 加载 head（地址已知）
  p = p->next       → 加载 p->next（地址 = head->next，需先完成上一次加载！）
  p = p->next       → 再次，地址依赖上一次加载的数据

关键问题：
  每次加载的地址依赖上一次加载的结果
  硬件无法在加载完成之前就知道下一个地址
  → 形成串行依赖链（serialized dependency chain）
  → 无法并行化，无法预取

"内存访问延迟不可隐藏"的情况：
  只有在 CPU 知道未来的内存地址时，才能提前发出请求
  指针追踪的特点是：地址 = f(当前数据)，CPU 需要先读数据才知道地址
  → 硬件束手无策
```

---

## 三、软件预取的指令与接口

### 3.1 GCC/Clang 内置函数

```cpp
// 语法：
__builtin_prefetch(const void* addr, int rw, int locality);

// 参数说明：
// addr     ：要预取的内存地址（可以是 null，无效地址被忽略）
// rw       ：0 = 预取用于读（默认），1 = 预取用于写
// locality ：0~3，数字越大 = 要求驻留的缓存层级越高
//   0 = 用后立即淘汰（Non-Temporal），尽量不污染 L1/L2
//   1 = 驻留到 L2/L3（第二级缓存）
//   2 = 驻留到 L2
//   3 = 驻留到 L1（最高优先级，默认）
```

### 3.2 Intel Intrinsics

```cpp
#include <xmmintrin.h>  // SSE
#include <immintrin.h>  // AVX

// 各种预取提示：
_mm_prefetch(const char* p, int i);

// i 的取值（常量）：
_MM_HINT_T0  = 3  // 载入到所有层级（L1/L2/L3）
_MM_HINT_T1  = 2  // 载入到 L2/L3
_MM_HINT_T2  = 1  // 载入到 L3
_MM_HINT_NTA = 0  // Non-Temporal: 尽量绕过缓存

// 示例：
_mm_prefetch((const char*)ptr, _MM_HINT_T0);   // 预取到 L1
_mm_prefetch((const char*)ptr, _MM_HINT_NTA);  // 流式读取，不污染缓存
```

### 3.3 对应的 x86 汇编指令

```asm
; __builtin_prefetch(ptr, 0, 3) → prefetcht0
prefetcht0  [rax]      ; 预取到 L1/L2/L3（最积极）

; __builtin_prefetch(ptr, 0, 2) → prefetcht1
prefetcht1  [rax]      ; 预取到 L2/L3

; __builtin_prefetch(ptr, 0, 1) → prefetcht2
prefetcht2  [rax]      ; 预取到 L3（LLC）

; __builtin_prefetch(ptr, 0, 0) → prefetchnta
prefetchnta [rax]      ; Non-Temporal Prefetch

; 这些指令的特点：
; 1. 总是成功（无效地址被硬件忽略，不产生异常）
; 2. 不保证何时执行（是"提示"而非命令）
; 3. 不改变程序语义（只影响性能）
```

---

## 四、预取提示：T0/T1/T2/NTA 的区别

### 4.1 详细对比

| 提示 | x86指令 | GCC locality | 目标缓存 | 适用场景 |
|------|---------|-------------|---------|---------|
| T0 | prefetcht0 | 3 | L1+L2+L3 | 即将多次使用的热数据 |
| T1 | prefetcht1 | 2 | L2+L3 | 将来使用但不立即 |
| T2 | prefetcht2 | 1 | L3 only | 大型数据集，用前较久 |
| NTA | prefetchnta | 0 | 尽量绕过 | 流式读取，一次性数据 |

### 4.2 T0 的适用场景

```cpp
// T0：数据很快会被大量使用，希望放入 L1

// 链表节点处理（代码中采用 locality=1，即 T2）
// 选择 T1 或 T0 取决于预取距离 vs 处理时间

// 如果处理一个节点需要大量计算（>100 cycles）：
//   数据会在 L2 "等候"太久，可能被驱逐 → 用 T0
__builtin_prefetch(next_node, 0, 3);  // T0：放入 L1

// 如果处理一个节点很快（< 20 cycles）：
//   预取距离需要大，T0 可能过早占用 L1 → 用 T1/T2
__builtin_prefetch(ahead_node, 0, 1); // T2：放入 L3，慢慢向上迁移
```

### 4.3 NTA 的特殊用途

```cpp
// Non-Temporal Access（非临时访问）
// 用途：流式读取大量数据，且数据只用一次（不想污染 L1/L2/L3）

// 场景：memcpy 一个 1 GB 的缓冲区，读取后就丢弃
// 普通读取：1 GB 数据全部进入 L3，驱逐其他有用数据 → L3 污染！
// NTA 读取：数据直接进入寄存器或较小的缓冲，不常驻 L3

for (size_t i = 0; i < n; i += 64/sizeof(float)) {
    _mm_prefetch((const char*)&arr[i + DIST], _MM_HINT_NTA);  // 预取用于流式读
    process(arr[i]);  // 处理当前数据
}
// arr 被顺序读取一次，NTA 提示 CPU：这些数据用完即弃
```

---

## 五、预取距离的选择

### 5.1 理论计算

```
预取距离（Prefetch Distance）= 提前多少步发出预取请求

设：
  L = 内存延迟（cycles） ≈ 200 cycles（DRAM）
  T = 处理一个节点所需时间（cycles）

最优预取距离 = L / T

例：
  DRAM 延迟 200 cycles
  处理每个节点：sum += p->value + 5 instructions ≈ 5 cycles

  预取距离 = 200 / 5 = 40 步

代码中 PREFETCH_DISTANCE = 20（prefetch_demo.cpp 第 12 行）
  较保守的选择，适合延迟 100~150 cycles（可能主要命中 L3）
```

### 5.2 预取距离的权衡

```
距离太小（< L/T）：
  预取发出时，数据还没到达（还在 DRAM 中）
  CPU 到达该节点时，预取未完成 → 仍然等待
  效果：预取无益

距离恰好（= L/T）：
  预取正好在需要时完成
  完美隐藏延迟

距离太大（> L/T）：
  数据在 CPU 真正需要前很久就已经在 cache 中
  可能被驱逐（占用 cache 太久）
  额外问题：大距离意味着大的 prefetch pointer 维护开销
             且需要先遍历 K 步获取 prefetch 指针（额外开销）
```

### 5.3 代码中的预取指针初始化

```cpp
// prefetch_demo.cpp 第 76-78 行
// 先把 prefetch_p 跑 PREFETCH_DISTANCE 步
Node* prefetch_p = head;
for (int i = 0; i < PREFETCH_DISTANCE && prefetch_p; i++)
    prefetch_p = prefetch_p->next;
// 此时 prefetch_p 指向 head 后第 PREFETCH_DISTANCE 个节点
// 之后 prefetch_p 和 p 并行前进，始终保持 PREFETCH_DISTANCE 的间距
```

---

## 六、代码深度解析：链表遍历的预取

### 6.1 链表节点的设计

```cpp
// prefetch_demo.cpp 第 17-22 行
struct Node {
    int   value;      // 4 字节（实际数据）
    Node* next;       // 8 字节（指向下一个节点的指针）
    char  padding[52]; // 52 字节（填充到 64 字节 = 1 cache line）
    // sizeof(Node) = 64 字节 = 1 cache line
};
```

为什么每个节点恰好 64 字节？

```
优势：
1. 每个节点独占一个 cache line → 加载 next 时不会捎带下一个节点的数据
   （避免无谓的预加载，这是 prefetch_demo 故意设计的"难题"）
2. 模拟真实场景：实际的链表节点（如 std::list<large_struct>）通常远大于指针
3. padding 模拟节点持有真实数据（如树节点、B+ 树叶子节点）
```

### 6.2 随机链表的构建

```cpp
// prefetch_demo.cpp 第 26-43 行
Node* build_random_list(int n) {
    // 分配 n 个节点（独立 new，位置随机散布在堆上）
    std::vector<Node*> ptrs(n);
    for (int i = 0; i < n; i++) ptrs[i] = new Node();
    // 各节点在堆上的物理地址是随机分散的
    // （模拟程序运行一段时间后内存碎片化的真实场景）

    // 随机打乱节点顺序（确保链表遍历顺序 != 物理内存顺序）
    std::mt19937 rng(42);
    std::shuffle(ptrs.begin(), ptrs.end(), rng);

    // 按随机化后的顺序链接
    for (int i = 0; i < n - 1; i++) {
        ptrs[i]->value = i;
        ptrs[i]->next  = ptrs[i+1];
    }
    ptrs[n-1]->value = n-1;
    ptrs[n-1]->next  = nullptr;
    return ptrs[0];
}
```

关键：节点的物理地址顺序与链表的逻辑顺序完全不同。
遍历链表时，每次 `p->next` 都跳到一个随机的物理地址 → 全部 cache miss。

### 6.3 无预取版本分析

```cpp
// prefetch_demo.cpp 第 57-65 行
long traverse_no_prefetch(Node* head) {
    long sum = 0;
    Node* p = head;
    while (p) {
        sum += p->value;  // 使用 p 的数据
        p = p->next;      // ← 加载下一个节点的指针
        // 此处：p->next 在内存中的位置完全随机
        // 下一次循环：访问 p（新的 p，地址随机）→ cache miss
        // 每次循环：1 次 cache miss × 200 cycles 延迟 = CPU 空等
    }
    return sum;
}

// 时间复杂度（内存访问）：N × DRAM 延迟 = N × 200 cycles
// N = 1,000,000：2 × 10^8 cycles ≈ 67 ms（3 GHz）
```

### 6.4 有预取版本分析

```cpp
// prefetch_demo.cpp 第 72-93 行
long traverse_prefetch(Node* head) {
    long sum = 0;

    // 步骤1：初始化 prefetch 指针（跑 PREFETCH_DISTANCE 步）
    Node* prefetch_p = head;
    for (int i = 0; i < PREFETCH_DISTANCE && prefetch_p; i++)
        prefetch_p = prefetch_p->next;
    // 现在 prefetch_p 比 p 超前 PREFETCH_DISTANCE = 20 步

    Node* p = head;
    while (p) {
        // 步骤2：为"超前 20 步"的节点发出预取请求
        if (prefetch_p) {
            __builtin_prefetch(prefetch_p, 0, 1);
            //                              ↑   ↑
            //                              rw  locality
            //    rw=0: 预取用于读（非写预取）
            //    locality=1: 预取到 L2/L3（T2 级别）
            //    理由：节点将在约 20 步后使用，不需要立即在 L1
            prefetch_p = prefetch_p->next;
        }

        // 步骤3：处理当前节点
        sum += p->value;   // ← 希望此时 p 已经在 cache 中
        p = p->next;
    }
    return sum;
}
```

```
时间线分析（PREFETCH_DISTANCE = 20，DRAM 延迟 200 cycles）：

节点 0  处理  ←────── 预取节点 20 ──────→ DRAM 传输中...
节点 1  处理  ←──── 预取节点 21 ────→
节点 2  处理  ←── 预取节点 22 ──→
...
节点 19 处理  ←预取节点 39→
节点 20 处理  ← 此时节点 20 的预取已完成（200 cycles 已过）→ L1 命中！
节点 21 处理  ← L1 命中 ！
...

实际效果：
  无预取：每节点等待 200 cycles = 200 cycles/节点
  有预取：20 节点初始化开销 + 之后每节点约 5~10 cycles = ~5 cycles/节点
  理论加速：200/5 = 40x（实际因多种因素约 2~3x）
```

---

## 七、各场景的预取策略

### 7.1 数组的顺序预取

```cpp
// 顺序数组：通常硬件预取已经足够，软件预取收益有限
// 但对于大步长或内存带宽受限的场景仍有用

static const int DIST = 16;  // 预取 16 个元素前
void process_array(float* arr, int n) {
    for (int i = 0; i < n; i++) {
        if (i + DIST < n)
            __builtin_prefetch(&arr[i + DIST], 0, 3);  // T0，即将使用
        compute(arr[i]);
    }
}
// 注意：对于简单的顺序访问，硬件预取通常足够，不需要手动
// 只有当 compute() 很慢时，才需要手动预取以保持 cache 热
```

### 7.2 间接数组访问

```cpp
// 间接索引：arr[index_arr[i]]，index_arr 的值随机
// 硬件能预测 index_arr 的访问（顺序），但无法预测 arr 的访问（随机）

void gather_sum(int* values, int* indices, int n, int DIST = 16) {
    for (int i = 0; i < n; i++) {
        // 预取未来访问的 values 元素
        if (i + DIST < n)
            __builtin_prefetch(&values[indices[i + DIST]], 0, 1);
        sum += values[indices[i]];  // 间接访问
    }
}
// 效果：预取 values[indices[i+DIST]]，隐藏随机访问的延迟
```

### 7.3 树遍历的预取

```cpp
// B+ 树或红黑树的层序遍历：预取子节点
struct TreeNode {
    int key;
    TreeNode* left;
    TreeNode* right;
    char data[50];  // 假设节点有数据
};

// BFS（层序遍历）：每层节点地址连续 → 相对适合预取
// DFS（深度优先）：子节点地址随机 → 可以预取"兄弟"节点

void dfs_prefetch(TreeNode* node) {
    if (!node) return;
    // 预取左右子节点
    if (node->left)  __builtin_prefetch(node->left, 0, 1);
    if (node->right) __builtin_prefetch(node->right, 0, 1);
    process(node->key);
    dfs_prefetch(node->left);
    dfs_prefetch(node->right);
}
// 限制：递归调用之前才预取，预取距离只有 1 层，对深树效果有限
```

### 7.4 哈希表查找的预取

```cpp
// 两阶段处理：先批量计算哈希，再批量查找
// 中间插入预取，隐藏查找的随机 cache miss

static const int BATCH = 16;  // 批大小

void hash_lookup_prefetch(int* keys, int n, HashMap& map) {
    for (int i = 0; i < n; i += BATCH) {
        int end = std::min(i + BATCH, n);

        // 阶段1：计算哈希并发出预取
        for (int j = i; j < end; j++) {
            size_t bucket = hash(keys[j]) % map.size();
            __builtin_prefetch(&map.buckets[bucket], 0, 1);
        }

        // 阶段2：执行实际查找（此时 bucket 可能已在 cache）
        for (int j = i; j < end; j++) {
            result[j] = map.lookup(keys[j]);
        }
    }
}
```

---

## 八、NT（Non-Temporal）存储：绕过缓存

### 8.1 NT 存储的动机

```
问题场景：
  写入大量数据（如清零 1 GB 缓冲区），数据不会被重用

普通写操作：
  写入 A → A 进入 L1（"写分配"）→ 污染 L1/L2/L3
  如果 A 之后不再读，这些 cache line 白白占用缓存空间
  → 驱逐其他有用数据 → cache 污染

NT（Non-Temporal）存储：
  写入 A → 直接写到内存，绕过 L1/L2/L3
  不污染 cache，不影响其他数据的 cache 驻留
```

### 8.2 NT 存储指令

```cpp
#include <immintrin.h>

// 非临时标量存储
_mm_stream_si32(int* addr, int val);    // 存 4 字节，绕过 cache
_mm_stream_si64(int64_t* addr, int64_t val);  // 存 8 字节

// 非临时 SIMD 存储
_mm_stream_ps(float* addr, __m128 val);   // 存 16 字节（SSE）
_mm256_stream_ps(float* addr, __m256 val); // 存 32 字节（AVX2）

// 示例：流式 memset（清零大缓冲区）
void nt_memset(float* arr, int n) {
    __m256 zero = _mm256_setzero_ps();
    for (int i = 0; i < n; i += 8) {
        _mm256_stream_ps(&arr[i], zero);  // NT 存储，不进 L1/L2/L3
    }
    _mm_sfence();  // 确保所有 NT 存储完成（sfence = Store Fence）
}
// 速度接近内存带宽上限（不受 cache 大小限制）
```

### 8.3 NT 存储的要求

```
NT 存储的使用约束：
1. 地址必须 16 字节对齐（_mm_stream_ps 要求 16B，_mm256_stream_ps 要求 32B）
2. 写入后必须调用 _mm_sfence()，确保其他线程可见
3. 只适用于"写了不再读"的场景
4. 避免混合 NT 存储和普通读同一 cache line（可能导致性能下降）

适合 NT 存储的场景：
  - 大型缓冲区的初始化（memset）
  - 视频帧写入（帧缓冲区每帧重写）
  - 网络数据包发送缓冲区
  - 日志文件追加写入
```

### 8.4 NT 存储 vs 普通写的性能对比

```bash
# 使用 stream benchmark 测量：
# 普通写：受 L1/L2/L3 write-allocate 开销影响
# NT 写：直接打到内存总线，接近理论带宽

# 典型结果（DDR4-3200 双通道）：
# 普通 memset（大缓冲区）：~20 GB/s（受 LLC 带宽限制）
# NT memset（_mm256_stream_ps）：~48 GB/s（接近 DRAM 理论带宽 51.2 GB/s）
```

---

## 九、编译与运行实验

### 9.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase07_prefetch -j$(nproc)
```

直接编译：

```bash
g++ -O2 -march=native -std=c++17 \
    phase07_prefetch/prefetch_demo.cpp \
    -o prefetch_demo
```

### 9.2 运行与预期输出

```bash
./prefetch_demo
```

预期输出（N=1,000,000 节点，随机链表）：

```
Building linked list (1000000 nodes, random order)...
sizeof(Node) = 64 bytes (1 cache line)
PREFETCH_DISTANCE = 20 nodes ahead

=== Linked List Traversal Benchmark ===
Without prefetch:    85.34 ms
With    prefetch:    28.71 ms  (distance=20)
Speedup: 2.97x
```

### 9.3 实验变体：调整预取距离

```cpp
// 修改 prefetch_demo.cpp 第 12 行：
static const int PREFETCH_DISTANCE = 5;   // 太小，延迟隐藏不完全
static const int PREFETCH_DISTANCE = 20;  // 原始值
static const int PREFETCH_DISTANCE = 40;  // 更大，适合高延迟
static const int PREFETCH_DISTANCE = 80;  // 可能初始化开销大，效果下降
```

```
DIST=5:  加速比约 1.5x（预取太早到来，可能被驱逐）
DIST=10: 加速比约 2.0x
DIST=20: 加速比约 3.0x（optimal区间）
DIST=40: 加速比约 2.5x（初始化开销增加）
DIST=80: 加速比约 2.0x（overhead 过大）
```

### 9.4 测量预取效果的原理

```bash
# 对比有/无预取版本的 LLC miss 数量
perf stat -e LLC-loads,LLC-load-misses \
          ./prefetch_demo

# 无预取版本：
#   LLC-load-misses ≈ 1,000,000（几乎每次节点访问都 miss）
#
# 有预取版本：
#   LLC-load-misses ≈ 200,000~300,000（大量 miss 被预取消除）
#   （部分 miss 因预取距离不足或节点访问冲突仍然存在）
```

---

## 十、perf 分析预取效果

### 10.1 基础测量

```bash
# 测量 cache miss 率（比较有无预取）
perf stat -e \
  L1-dcache-loads,L1-dcache-load-misses,\
  LLC-loads,LLC-load-misses \
  ./prefetch_demo

# 无预取版本（第一次运行 traverse_no_prefetch 期间）的预期：
# LLC-load-misses / LLC-loads ≈ 90%（几乎每次都 miss 到 DRAM）
#
# 有预取版本（traverse_prefetch 期间）：
# LLC-load-misses / LLC-loads ≈ 20~30%（大量 miss 被消除）
```

### 10.2 使用 perf record 定位预取效果

```bash
# 记录 LLC miss 的热点
perf record -e LLC-load-misses:u -g ./prefetch_demo
perf report --stdio

# 无预取版本：
# 热点在 traverse_no_prefetch 的 while 循环
# Samples: 95% 在 sum += p->value 这行（内存加载停顿）

# 有预取版本：
# 热点分散，sum += p->value 的停顿减少
```

### 10.3 MEM_TRANS_RETIRED 事件（Intel）

```bash
# 更精确：测量真实的 DRAM 访问次数
perf stat -e \
  mem_trans_retired.load_latency_gt_128,\  # 延迟 >128 cycles 的加载（通常是 DRAM）
  mem_trans_retired.load_latency_gt_32   \ # 延迟 >32 cycles 的加载（L3 miss）
  ./prefetch_demo

# 预期：有预取版本，high-latency load 显著减少
```

---

## 十一、预取的副作用与注意事项

### 11.1 预取可能降低性能的情况

```
情况1：数据已经在 L1 中（重复预取）
  重复的 prefetch 指令本身消耗执行时间（虽然很少，~1 cycle）
  对于已在 L1 的数据，prefetch 是无用的开销

情况2：预取竞争带宽（Bandwidth Saturation）
  系统内存带宽已经饱和时，额外的预取请求反而增加拥塞
  → 预取加剧带宽压力，反而降低速度

情况3：预取错误的数据（污染 cache）
  过激的预取驱逐了有用的数据 → cache 抖动（Thrashing）
  例：预取了永远不会被使用的数据（因为条件分支不成立）

情况4：小数据集（数据已在 L3 内）
  对 L3 中的数据发 prefetch，CPU 可能忽略（L3 延迟约 40 cycles，可接受）
  prefetch 指令的开销可能不值得
```

### 11.2 预取与 Out-of-Order 执行

```
现代 CPU 的乱序执行（Out-of-Order Execution）和超前执行（Speculative Execution）
本身就是一种"隐式预取"：

CPU 会超前计算内存地址（即使数据未就绪）：
  mov rax, [p]       ; 加载 p->next（等待 DRAM）
  ← OoO 引擎同时执行下面的独立指令 →
  add rdi, 1         ; 无关指令，可以继续执行
  ...
  ; 等 [p] 就绪后，执行 p = p->next

但对于指针追踪（p = p->next），每次 load 依赖上一次 load 的结果
→ OoO 无法并行化（数据依赖链）
→ 需要软件预取打破依赖
```

### 11.3 预取的正确性保证

```cpp
// prefetch 不会引发内存访问异常（即使地址无效）
// 所以可以"盲目"预取，不需要额外的边界检查

// 安全的预取（即使可能越界）：
if (prefetch_p) {
    __builtin_prefetch(prefetch_p, 0, 1);  // 安全：即使 prefetch_p 在最后一个节点
    prefetch_p = prefetch_p->next;         // 可能变为 nullptr
}
// 下次循环时 if (prefetch_p) 检查会阻止 prefetch(nullptr)
// 即使 prefetch(nullptr)，x86 硬件也会安全忽略，不产生异常
```

---

## 十二、总结

### 12.1 软件预取的适用场景总结

| 访问模式 | 硬件预取 | 软件预取收益 | 推荐做法 |
|---------|---------|------------|---------|
| 顺序数组 | 完美 | 几乎无 | 不需要 |
| 固定步长 | 良好 | 小 | 通常不需要 |
| 间接索引 | 无 | 显著（2~4x） | 推荐 |
| 链表遍历 | 无 | 显著（2~4x） | 推荐 |
| 树遍历（BFS） | 部分 | 中等（1.5~2x） | 可选 |
| 哈希表查找 | 无 | 显著（2~3x） | 推荐（批量） |
| 随机访问 | 无 | 有限（<1.5x） | 需要预知地址 |

### 12.2 预取距离选择指南

```
DRAM 延迟 = L cycles
处理时间 = T cycles/元素

推荐预取距离 = L / T × 1.2（留 20% 余量）

典型值：
  DRAM 延迟 200 cycles，处理 5  cycles/节点 → DIST = 40~50
  DRAM 延迟 200 cycles，处理 20 cycles/节点 → DIST = 10~12
  L3   延迟 40  cycles，处理 5  cycles/节点 → DIST = 8~10

实践：从 DIST=16 开始实验，用 perf 验证效果
```

### 12.3 预取的三个层次

```mermaid
graph TD
    A["内存访问性能问题"] --> B{问题类型？}
    B -->|"顺序/规律访问"| C["硬件预取已足够\n确认 -march=native 开启"]
    B -->|"指针追踪/间接访问"| D["软件预取\n__builtin_prefetch"]
    B -->|"流式写入大数据"| E["NT 存储\n_mm256_stream_ps + _mm_sfence"]
    D --> F["选择预取距离\nDIST = 内存延迟 / 处理时间"]
    D --> G["选择提示级别\nT0: 热数据，T1/T2: 中等，NTA: 流式读"]
    F --> H["用 perf 验证 LLC-miss 减少"]
```

### 12.4 核心原则

```
原则 1：硬件预取不能处理指针追踪 → 使用软件预取
原则 2：预取距离 = 内存延迟 / 处理时间（理论值，需实验验证）
原则 3：提示级别 T0/T1/T2 影响数据放置层级，根据使用时机选择
原则 4：NT 存储用于"写了不再读"的大批量写入
原则 5：预取是提示，不是命令，不改变程序语义
原则 6：用 perf 测量 LLC-miss 变化，而非猜测预取效果
```

---

*上一章：[Phase 06 — 分支预测优化](../phase06_branch_prediction/README.md)*
*返回模块首页：[Module 03 — 内存缓存优化](../README.md)*
