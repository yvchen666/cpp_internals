# Phase 04 — False Sharing：多核缓存一致性的隐形杀手

## 目录

1. [False Sharing 的本质](#一false-sharing-的本质)
2. [MESI 协议的运作机制](#二mesi-协议的运作机制)
3. [False Sharing 的产生过程（逐步分析）](#三false-sharing-的产生过程逐步分析)
4. [True Sharing vs False Sharing](#四true-sharing-vs-false-sharing)
5. [代码深度解析](#五代码深度解析)
6. [解决方案：Cache Line 填充](#六解决方案cache-line-填充)
7. [用 perf 检测 False Sharing](#七用-perf-检测-false-sharing)
8. [代价权衡：填充的内存开销](#八代价权衡填充的内存开销)
9. [线程私有数据的设计模式](#九线程私有数据的设计模式)
10. [典型场景分析](#十典型场景分析)
11. [编译与运行实验](#十一编译与运行实验)
12. [进阶：硬件计数器深度分析](#十二进阶硬件计数器深度分析)
13. [总结](#十三总结)

---

## 一、False Sharing 的本质

### 1.1 定义

**False Sharing（假共享）**：两个线程分别写**不同的变量**，但这两个变量恰好位于同一个 64 字节的 cache line 上。结果：即使两个线程完全不共享数据，cache 层面的一致性流量仍然会导致严重的性能下降。

```
关键矛盾：
  逻辑上：counter[0] 和 counter[1] 是独立变量，没有共享
  物理上：它们在内存中相邻，位于同一 cache line
  结果：CPU 以 cache line 为粒度管理一致性 → 假共享！
```

### 1.2 与真共享的对比

```
True Sharing（真共享）：
  两个线程访问同一个变量（如共享计数器 atomic<int>）
  → 需要同步，性能损失是语义必需的

False Sharing（假共享）：
  两个线程访问不同变量，但它们在同一 cache line
  → 完全可避免的性能损失，是设计缺陷
```

---

## 二、MESI 协议的运作机制

### 2.1 四个状态详解

| 状态 | 缩写 | 含义 | 可以直接读？ | 可以直接写？ |
|------|------|------|-----------|-----------|
| **Modified** | M | 数据已被修改，仅本核持有，DRAM 已过期 | 是 | 是 |
| **Exclusive** | E | 数据未被修改，仅本核持有，与 DRAM 一致 | 是 | 是（→M） |
| **Shared** | S | 数据未被修改，多核共同持有 | 是 | 需先发 Invalidate |
| **Invalid** | I | 本核的副本已过期/不存在 | 否（需重新加载） | 否 |

### 2.2 MESI 状态转换图

```mermaid
stateDiagram-v2
    [*] --> I : 初始状态（cache line 不存在）

    I --> E : 本核读取\n（其他核无此 cache line）
    I --> S : 本核读取\n（其他核也有此 cache line）
    I --> M : 本核写入\n（其他核无此 cache line）

    E --> M : 本核写入（无需广播，直接 I→M）
    E --> S : 其他核读取（本核降级为 Shared）
    E --> I : 其他核写入（本核 Invalidated）

    S --> M : 本核写入\n（先广播 Invalidate，其他核变 I）
    S --> I : 其他核写入（收到 Invalidate 消息）

    M --> S : 其他核读取\n（本核先写回 DRAM，两核都变 S）
    M --> I : 其他核写入\n（本核写回 DRAM，对方获得 M）
```

### 2.3 核间通信的延迟

```
各种 MESI 状态转换的开销：

I → E（从 DRAM 加载，其他核无此行）：~200 cycles
I → S（从 DRAM 加载，其他核 Snoop 响应）：~50-100 cycles
M → I（写回 + 对方获得 M）：~40-100 cycles（核间传输）

False Sharing 的关键路径：
  Core0: M → I（收到 Invalidate，需要写回）
  Core1: I → M（等待 Core0 写回，然后获得独占权）

往返延迟 ≈ 40-100 cycles = 与 L3 Cache miss 相当！
```

---

## 三、False Sharing 的产生过程（逐步分析）

### 3.1 时间线分析

```
初始状态：counter[0] 和 counter[1] 在同一 cache line，均为 Invalid

时间 t=0：
  Core0 读取 counter[0]
  → 从 DRAM 加载整个 64B cache line（含 counter[1]）
  → Core0 的 cache line 状态：Exclusive

时间 t=1：
  Core1 读取 counter[1]（也在同一 cache line）
  → Core1 Snoop 总线，发现 Core0 有此 cache line（E 状态）
  → Core0 降级：E → S，Core1 获得：I → S
  → 两核均为 Shared 状态

时间 t=2：
  Core0 写入 counter[0]（counter[0]++ ）
  → Core0 发送 Invalidate 消息到 Core1
  → Core1 的 cache line 变为 Invalid！（虽然 counter[1] 没变）
  → Core0 获得 Exclusive，然后 Modified

时间 t=3：
  Core1 写入 counter[1]（counter[1]++）
  → Core1 的 cache line 是 Invalid，必须重新获取
  → Core1 发送请求，Core0 必须先写回（M → ?）
  → Core0 写回 cache line 到 LLC 或直接 Core-to-Core 传输
  → Core1 获得 Modified

时间 t=4：
  Core0 再次写入 counter[0]
  → 同 t=2，再次 Invalidate Core1
  → ... 无限循环，称为 cache line 乒乓（Ping-Pong）
```

### 3.2 乒乓效应的可视化

```
时间 →
         t=0   t=1   t=2   t=3   t=4   t=5   t=6
Core0:  [E]   [S]   [M]   [I]   [M]   [I]   [M]
Core1:  [I]   [S]   [I]   [M]   [I]   [M]   [I]
        │     │     │     │     │     │     │
        读    读    写0   写1   写0   写1   写0
        CL    CL    ─────Invalidate→───────→
                    ←─Invalidate─────────────

每次写操作都触发跨核通信（~40-100 cycles 惩罚）
在 100M 次迭代中：每次操作都可能触发 Invalidate
实际有效工作时间极少
```

---

## 四、True Sharing vs False Sharing

### 4.1 区别示例

```cpp
// True Sharing：两个线程写同一个 counter
std::atomic<long> shared_counter = 0;

void worker_true_sharing() {
    for (long i = 0; i < ITERS; i++)
        shared_counter++;  // 原子递增，真正的数据竞争
}
// 性能差的原因：原子操作本身的锁/CAS 开销 + cache 一致性

// False Sharing：两个线程写不同的 counter，但相邻
long counters[NTHREADS];  // counters[0] 和 counters[1] 相邻！

void worker_false_sharing(int tid) {
    for (long i = 0; i < ITERS; i++)
        counters[tid]++;  // 各写各的，但 cache line 冲突！
}
// 性能差的原因：完全是 cache line 层面的假冲突

// 无 Sharing（正确设计）
alignas(64) long padded_counters[NTHREADS];  // 不够，见下文
// 正确：每个 counter 独占 64 字节
```

### 4.2 性能影响对比

```
典型测量（4线程，100M次递增）：

True Sharing（atomic）：~3000 ms（原子操作序列化）
False Sharing（packed long）：~2000-4000 ms（依赖 cache 竞争程度）
No Sharing（padded）：~100-200 ms（每线程本地写）

False Sharing 可以和 True Sharing 一样慢，甚至更慢（cache 乒乓频率高）！
```

---

## 五、代码深度解析

### 5.1 PackedCounter：演示 False Sharing

```cpp
// false_sharing.cpp 第 17-19 行
struct PackedCounter {
    volatile long value;   // 8 字节
    // 没有 padding → 多个 counter 紧密相邻
};
// sizeof(PackedCounter) = 8 bytes
// 每个 cache line（64B）容纳 8 个 PackedCounter
// 4 个线程的 counter 全部在同一个或相邻的 cache line
```

为什么用 `volatile`？

```
volatile 的作用：告诉编译器不要把 value 缓存在寄存器中
                 每次访问都必须生成实际的内存读写指令

若不用 volatile，编译器可能优化为：
  long tmp = 0;
  for (long i = 0; i < ITERS; i++) tmp++;
  counters[tid].value = tmp;
  → 只有最后一次写内存，false sharing 效果消失！

注意：volatile 不提供原子性，这里没有竞争（每个线程写不同 counter），
      所以不需要原子操作，只需要防止编译器优化。
```

### 5.2 PaddedCounter：消除 False Sharing

```cpp
// false_sharing.cpp 第 24-27 行
struct alignas(64) PaddedCounter {
    volatile long value;   // 8 字节（实际数据）
    char pad[56];          // 56 字节填充
    // sizeof(PaddedCounter) = 64 字节 = 1 cache line
};
```

`alignas(64)` 的双重作用：
1. **对齐**：确保结构体的起始地址是 64 的倍数
2. **大小约束**：配合 `pad[56]`，使 `sizeof = 64`

```
内存布局：
  &counters[0] = 0x100（64的倍数）
  &counters[1] = 0x140（+64字节）
  &counters[2] = 0x180（+64字节）
  &counters[3] = 0x1C0（+64字节）

每个 counter 独占一个 cache line，
Core0 写 counters[0] 不会影响 Core1 的 counters[1] 所在 cache line
```

### 5.3 worker 模板

```cpp
// false_sharing.cpp 第 31-35 行
template<typename Counter>
void worker(Counter* counters, int tid) {
    for (long i = 0; i < ITERS; i++)
        counters[tid].value++;
    // 每次递增：
    // 1. 读 counters[tid].value（volatile read → 内存访问）
    // 2. 加 1
    // 3. 写 counters[tid].value（volatile write → 内存访问）
    // 共 ITERS = 100M 次读写操作
}
```

为什么用 `volatile` 而不是 `atomic`？
- 本实验中每个线程只写自己的 counter，无真正的数据竞争
- `atomic` 会引入原子操作开销，掩盖 false sharing 效果
- `volatile` 只防止编译器优化，不添加额外开销

### 5.4 bench 函数

```cpp
// false_sharing.cpp 第 37-58 行
template<typename Counter>
double bench(const char* name) {
    std::vector<Counter> counters(NTHREADS);
    for (int i = 0; i < NTHREADS; i++) counters[i].value = 0;

    auto t0 = Clock::now();
    std::vector<std::thread> threads;
    for (int i = 0; i < NTHREADS; i++)
        threads.emplace_back(worker<Counter>, counters.data(), i);
    for (auto& t : threads) t.join();
    auto t1 = Clock::now();
    // ...
}
```

注意：`std::vector<Counter>` 的内存分配对 PaddedCounter 而言，
vector 的内部存储是 new[]，通常返回 16 或 64 字节对齐的内存，
但 `alignas(64)` 配合 `operator new` 在 C++17 中保证对齐。

---

## 六、解决方案：Cache Line 填充

### 6.1 方法一：alignas + pad

```cpp
// 推荐方法（代码中采用）
struct alignas(64) PaddedCounter {
    volatile long value;
    char pad[64 - sizeof(long)];   // 自适应填充大小
    // sizeof = 64 字节，1 个 cache line
};
```

### 6.2 方法二：C++17 hardware_destructive_interference_size

```cpp
#include <new>

// hardware_destructive_interference_size = 硬件 cache line 大小（通常64）
// 使用标准库常量，避免硬编码
struct alignas(std::hardware_destructive_interference_size) Counter {
    volatile long value;
    char pad[std::hardware_destructive_interference_size - sizeof(long)];
};
```

### 6.3 方法三：每线程独立数据（Thread-local storage）

```cpp
// 完全消除 false sharing：每线程有自己的副本
thread_local long local_counter = 0;

void worker_tls() {
    for (long i = 0; i < ITERS; i++)
        local_counter++;  // 栈变量，每线程独立，无任何共享
}

// 合并：在所有线程完成后求和
long total = 0;
for (auto& t : threads) t.join();
// 需要特殊机制收集各线程的 local_counter
```

### 6.4 方法四：NUMA-aware 内存分配

```cpp
// 在多 NUMA socket 系统上，还需要保证数据在本 socket 上
#include <numa.h>

Counter* create_local_counter(int cpu_id) {
    int node = numa_node_of_cpu(cpu_id);
    void* ptr = numa_alloc_onnode(sizeof(Counter), node);
    return new(ptr) Counter();
}
```

---

## 七、用 perf 检测 False Sharing

### 7.1 基础检测

```bash
# 编译
g++ -O2 -std=c++17 -pthread \
    phase04_false_sharing/false_sharing.cpp \
    -o false_sharing_bench

# 基础性能计数器（对比 packed vs padded）
perf stat -e cache-misses,cache-references,\
             cycles,instructions \
             ./false_sharing_bench

# Packed counters 的典型输出：
# 400,000,000  cache-misses     # 极高！
#   2,500,000  cache-references
# → miss 率 = 160%（每次 cache miss 还引发更多 miss）

# Padded counters 的典型输出：
#     200,000  cache-misses     # 正常
# 1,600,000,000  cache-references
# → miss 率 < 0.1%
```

### 7.2 使用 perf c2c 专项检测

`perf c2c`（Cache-to-Cache）是专门用于检测 false sharing 的工具：

```bash
# 需要 Linux 4.14+ 和 Intel/AMD 处理器

# 记录 cache-to-cache 传输事件
sudo perf c2c record -F 10000 -ag -- ./false_sharing_bench

# 显示报告（显示 cache line 的竞争情况）
sudo perf c2c report --call-graph none

# 输出示例（False Sharing 情况）：
# =================================================
# Shared Cache Line Distribution Pareto
# -------------------------------------------------
#        0 Total records
#        0 Locked Access Records
#       16 Uncacheable Records
# -------------------------------------------------
# Index      Cacheline  Tot  HITMs  ...  Pid  CPUcnt
#     0  0x7f..ab12c0  1024    512  ...  pid     2   ← 高 HITM = false sharing
#
# 解读：HITMs（Hit Modified）= 访问到另一个核刚修改的 cache line
# HITMs 数量高 = 明显的 false sharing
```

### 7.3 Intel VTune 检测

```bash
# Intel VTune Profiler（更详细的分析）
vtune -collect memory-access ./false_sharing_bench

# 查看 "Contested Accesses"（争用访问）报告
# 会直接指出哪些变量存在 false sharing
```

### 7.4 手工验证方法

```bash
# 思路：如果去掉并行（单线程），程序应该很快
# 如果并行版比单线程慢很多（而不是快），说明有 false sharing

# 运行 4 线程 packed 版本
time ./false_sharing_bench

# 比较：单线程执行 4×ITERS 次
# 如果 4线程 >> 单线程时间，说明严重的跨核同步开销
```

---

## 八、代价权衡：填充的内存开销

### 8.1 内存开销计算

```
未填充（PackedCounter = 8 字节）：
  4 线程 × 8 字节 = 32 字节总计

填充后（PaddedCounter = 64 字节）：
  4 线程 × 64 字节 = 256 字节总计
  开销增加：8× 内存使用

对于小规模（线程数 ≤ 几十）：影响可忽略不计
对于大规模（1000 线程 × 1000 counter）：
  未填充：8 MB
  填充后：64 MB → 显著增加
```

### 8.2 内存 vs 性能的权衡

```
填充带来的内存浪费：
  每个 cache line = 64 字节，仅使用 8 字节（利用率 12.5%）
  但这是单线程私有的 L1 数据，不是共享数据，内存浪费可以接受

何时不填充（接受一定 false sharing）：
  1. 线程数 × counter 数量导致内存开销不可接受
  2. 写操作频率低（偶尔写，不构成持续 ping-pong）
  3. 多个 counter 本身有访问相关性（常一起访问）

何时必须填充：
  1. 每线程的数据被高频写入（如计数器、累加器）
  2. 性能分析确认 false sharing 是瓶颈
  3. 实时系统要求稳定的延迟
```

### 8.3 替代方案：减少写频率

```cpp
// 方案：先在寄存器/局部变量中累加，最后才写到共享内存
void worker_local_batch(Counter* counters, int tid) {
    long local = 0;
    for (long i = 0; i < ITERS; i++)
        local++;                    // 局部变量，在寄存器中，无内存访问
    counters[tid].value = local;    // 只写一次！彻底消除 false sharing
}
// 注意：这种方案语义上要求 ITERS 次递增的最终结果，而非中间状态
```

---

## 九、线程私有数据的设计模式

### 9.1 线程本地存储（TLS）

```cpp
#include <thread>

// 方法1：thread_local 关键字
thread_local long thread_counter = 0;

void worker() {
    for (long i = 0; i < ITERS; i++) thread_counter++;
}

// 方法2：基于 thread id 的数组（本文代码采用）
alignas(64) long counters[MAX_THREADS];  // 手动保证对齐

void worker(int tid) {
    for (long i = 0; i < ITERS; i++) counters[tid]++;
}
```

### 9.2 每线程数据结构（Per-Thread State）

```cpp
// 设计原则：将线程独占的数据放在同一个 cache line 对齐的结构中
struct alignas(64) ThreadState {
    // 高频访问的数据（前 64 字节）
    long counter;       // 8B
    long pending;       // 8B
    int  thread_id;     // 4B
    int  work_queue_sz; // 4B
    // ... 填满 64 字节
    char _pad[64 - 24]; // 填充

    // 低频访问的数据（可以不对齐，单线程访问无 false sharing）
    std::string name;
    std::vector<int> history;
};

std::array<ThreadState, MAX_THREADS> thread_states;
```

### 9.3 内存池的 False Sharing

```cpp
// 危险：多线程共享同一个内存池的 free list header
struct MemoryPool {
    Node* free_list;  // 8 字节
    // 多线程并发分配时，free_list 是热竞争点
    // 且如果 MemoryPool 对象紧密排列，多个池互相 false sharing
};

// 正确：每线程一个池，且池头部对齐
struct alignas(64) PerThreadPool {
    Node* free_list;
    char _pad[56];  // 防止与其他线程的池 false sharing
};
```

---

## 十、典型场景分析

### 10.1 全局计数器（最常见场景）

```cpp
// 场景：统计各线程处理的请求数
long request_counts[NUM_WORKERS];  // 危险！连续分配，相互 false sharing

// 修复：
struct alignas(64) Counter {
    std::atomic<long> value;
    char pad[64 - sizeof(std::atomic<long>)];
};
Counter request_counts[NUM_WORKERS];
```

### 10.2 std::mutex 的 False Sharing

```cpp
// 常见陷阱：多个互斥锁数组
std::mutex mutexes[N];  // sizeof(mutex) 通常是 40 或 56 字节
                         // 多个 mutex 可能共享 cache line！

// 修复：
struct alignas(64) AlignedMutex {
    std::mutex m;
    char pad[64 - sizeof(std::mutex)];
};
AlignedMutex mutexes[N];
```

### 10.3 生产者-消费者队列

```cpp
// 无锁队列中的 head 和 tail 指针
struct RingBuffer {
    std::atomic<size_t> head;  // 生产者修改
    std::atomic<size_t> tail;  // 消费者修改
    // 两者紧邻 → false sharing！

    Data buffer[SIZE];
};

// 修复：将 head 和 tail 分隔到不同 cache line
struct alignas(64) RingBufferFixed {
    alignas(64) std::atomic<size_t> head;  // 生产者独占 cache line
    alignas(64) std::atomic<size_t> tail;  // 消费者独占 cache line
    Data buffer[SIZE];
};
```

### 10.4 线程池的任务队列

```cpp
// 每线程工作队列（Work Stealing 设计）
struct alignas(64) WorkQueue {
    std::atomic<int> head{0};   // 工作线程修改（弹出）
    std::atomic<int> tail{0};   // 工作线程修改（推入）
    // head 和 tail 在同一 cache line：同一线程访问，OK（不是 false sharing）

    Task tasks[MAX_TASKS];
};
// 但 WorkQueue 本身需要对齐，防止不同线程的 queue 互相 false sharing
std::array<WorkQueue, NUM_THREADS> work_queues;  // 每个 64B 对齐
```

---

## 十一、编译与运行实验

### 11.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase04_false_sharing -j$(nproc)
```

直接编译：

```bash
g++ -O2 -std=c++17 -pthread \
    phase04_false_sharing/false_sharing.cpp \
    -o false_sharing_bench
```

### 11.2 运行与预期输出

```bash
./false_sharing_bench
```

预期输出（4 线程，100M 次迭代）：

```
=== False Sharing Benchmark ===
  Threads: 4, Iterations per thread: 100000000

  Packed counters:     2850.3 ms  (sizeof Counter = 8 bytes)
  Padded counters:      185.7 ms  (sizeof Counter = 64 bytes)

Speedup: 15.3x

Explanation:
  Packed: 8 bytes each -> 8 counters share a cache line
  Padded: 64 bytes each -> 1 counter per cache line
  With false sharing, cores fight over the same cache line
  even though they write different variables.
```

### 11.3 实验变体

```bash
# 减少线程数，观察 false sharing 减弱
# 修改代码：NTHREADS = 2（只有 2 个 counter，仍在同一 CL）

# 增加线程数，观察 false sharing 加剧
# 修改代码：NTHREADS = 8（8 个 counter 全在 1-2 个 CL）

# 绑定 CPU（排除 NUMA 影响）
taskset -c 0-3 ./false_sharing_bench  # 4 线程绑定到同一个物理 CPU 的 4 个核

# 跨 NUMA 测试（false sharing 更严重，因 NUMA 延迟更高）
numactl --cpunodebind=0,1 ./false_sharing_bench  # 线程分布在两个 socket
```

### 11.4 perf 验证

```bash
# 对比两种版本的 cache miss 数量
perf stat -e cache-misses ./false_sharing_bench 2>&1

# Packed 版本应有极高的 cache-misses
# Padded 版本应有极低的 cache-misses（接近 0）

# 更精确：只测 LLC（L3）miss
perf stat -e LLC-loads,LLC-load-misses ./false_sharing_bench
```

---

## 十二、进阶：硬件计数器深度分析

### 12.1 HITM（Hit Modified Lines）计数器

```
HITM = 访问到另一个核处于 Modified 状态的 cache line
HITM 是 false sharing 最直接的硬件证据

Intel 的相关 PMU 事件：
  MEM_LOAD_L3_HIT_RETIRED.XSNP_HITM  : L3 hit but in Modified state in another core
  OFFCORE_RESPONSE:request=DEMAND_DATA_RD,response=L3_HIT_SNOOP_HITM

perf 命令：
perf stat -e \
  mem_load_retired.l3_hit,\
  mem_load_retired.l3_miss,\
  offcore_response.demand_data_rd.l3_hit.snoop_hitm \
  ./false_sharing_bench
```

### 12.2 解读硬件计数器

```
正常程序（无 false sharing）：
  L3 miss：< 1% of L3 accesses
  HITM：接近 0

False sharing 严重的程序：
  L3 miss：可能 50%+（每次都要重新获取被另一核 Modified 的 cache line）
  HITM：占 L3 miss 的大部分

经验阈值：
  HITM 占 L3 miss 的 5% 以上 → 值得优化
  HITM 占 L3 miss 的 20% 以上 → 明显的 false sharing 问题
```

---

## 十三、总结

### 13.1 False Sharing 检查清单

```
检查点 1：相邻数据结构
  □ 多线程写入的变量/结构体是否相邻分配？
  □ 全局变量/数组是否有多线程写入？

检查点 2：对齐验证
  □ 高频写入的多线程数据是否 alignas(64)？
  □ sizeof 是否是 64 的倍数？

检查点 3：访问模式
  □ 是高频写入（每次循环）还是低频更新？
  □ 写操作是否真正需要实时可见（volatile），还是可以批量？

检查点 4：测量验证
  □ 并行版本是否比预期的慢？（比单线程还慢？）
  □ perf c2c 或 HITM 计数器是否异常高？
```

### 13.2 修复优先级

```
性能损失最大 → 修复优先级最高：

1. 生产者-消费者队列的 head/tail 指针（极高频率）
2. 各线程的计数器/累加器
3. 多线程共享的互斥锁数组
4. 频繁访问的全局标志位

一般不需要修复：
- 初始化阶段写入，之后只读的数据
- 每秒写入次数 < 1000 的数据
- 在同一核运行的不同协程/任务
```

### 13.3 关键规律

```
规律 1：False Sharing = 不同变量 + 同一 cache line + 多核写
规律 2：修复代价 = 内存增加 8× 但性能可提升 10~20×
规律 3：perf c2c 是最直接的检测工具
规律 4：alignas(64) + pad = 最简单的修复方法
规律 5：thread_local 或批量写入 = 更高级的修复方法
规律 6：消除 False Sharing 后，还需检查 True Sharing（原子操作）
```

---

*上一章：[Phase 03 — AoS vs SoA 数据布局](../phase03_aos_soa/README.md)*
*下一章：[Phase 05 — 内存对齐与 Padding](../phase05_alignment/README.md)*
