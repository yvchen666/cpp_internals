# Phase 01 — 缓存层级与 Cache Line 延迟测量

## 一、为什么缓存如此重要？

现代 CPU 的计算速度远超内存带宽。如果每次访问内存都要等待 DRAM，CPU 将有 90% 以上的时间处于等待状态。
缓存（Cache）是解决这一矛盾的核心机制。

```
CPU 运算速度    ~1 ns / 指令
L1 Cache 延迟  ~4 cycles  ≈ 1.3 ns
L2 Cache 延迟  ~12 cycles ≈ 4 ns
L3 Cache 延迟  ~40 cycles ≈ 13 ns
DRAM 延迟      ~200 cycles ≈ 65 ns
```

**结论**：访问 DRAM 比 L1 Cache 慢 **50 倍**。写代码时必须把缓存命中率放在首位。

---

## 二、缓存层级结构

```mermaid
graph TD
    CPU["CPU Core"]
    L1I["L1 I-Cache\n32 KB, 4 cycles\n每核独占"]
    L1D["L1 D-Cache\n32 KB, 4 cycles\n每核独占"]
    L2["L2 Cache\n256 KB, 12 cycles\n每核独占"]
    L3["L3 Cache (LLC)\n8~32 MB, 40 cycles\n所有核共享"]
    RAM["DRAM\n8~64 GB, 200 cycles"]
    DISK["磁盘 / SSD\n GB~TB, μs~ms"]

    CPU --> L1I
    CPU --> L1D
    L1I --> L2
    L1D --> L2
    L2 --> L3
    L3 --> RAM
    RAM --> DISK
```

---

## 三、Cache Line：数据搬运的最小单位

**Cache Line = 64 字节**（x86-64 平台标准）。

当你读取一个 `int`（4 字节），CPU 实际上会把包含它的整个 64 字节都载入 L1。
这意味着：
- 访问相邻内存时，第一次 miss 之后后续都会 hit（**空间局部性**）
- 反复访问同一数据时会留在缓存（**时间局部性**）

```
Cache Line (64 bytes)
┌────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┬────┐
│int │int │int │int │int │int │int │int │int │int │int │int │int │int │int │int │
│ 0  │ 1  │ 2  │ 3  │ 4  │ 5  │ 6  │ 7  │ 8  │ 9  │10  │11  │12  │13  │14  │15 │
└────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┴────┘
访问 arr[0] → 整个 64 字节进 L1 → arr[1]~arr[15] 也在缓存里了
```

---

## 四、测量缓存延迟的方法：指针追踪（Pointer Chasing）

直接顺序访问会被硬件预取器预测，无法测出真实延迟。
**指针追踪**：数组中每个元素存放下一个访问位置的下标，形成随机链表，预取器无法预测。

```mermaid
flowchart LR
    A["arr[0] = 47"] --> B["arr[47] = 12"] --> C["arr[12] = 83"] --> D["arr[83] = ..."]
```

- **stride=1（顺序访问）**：硬件预取器全程命中，测到的是带宽而非延迟
- **stride=16（跨 cache line）**：每次访问新 cache line，测出 cache 层级延迟
- **随机访问（pointer chasing）**：完全打败预取器，最真实的延迟测量

---

## 五、三种访问模式的 Assembly 视角

```cpp
// 顺序访问 - 编译器 + 硬件预取全力优化
for (int i = 0; i < N; i++) sum += arr[i];
// 汇编：mov eax, [rdi + rcx*4] — 步长规律，预取器爱死它

// 跨 cache line 访问 - 每次必须等新 cache line 加载
for (int i = 0; i < N; i += 16) sum += arr[i];
// 汇编：mov eax, [rdi + rcx*64] — 步长 64 字节

// 随机访问 - 预取器束手无策
idx = arr[idx];  // 下一个地址依赖当前数据
// 汇编：mov rcx, [rdi + rcx*8] — 数据依赖链，无法并行
```

---

## 六、perf stat 的使用方法

```bash
# 编译
g++ -O2 -march=native latency_bench.cpp -o latency_bench

# 基本性能计数器
perf stat ./latency_bench

# 重点关注的指标：
# cache-misses          : L3 cache miss 次数
# cache-references      : L3 cache 访问次数
# LLC-load-misses       : Last Level Cache load miss
# L1-dcache-load-misses : L1 data cache miss

# 详细缓存统计
perf stat -e L1-dcache-loads,L1-dcache-load-misses,\
             LLC-loads,LLC-load-misses ./latency_bench

# 示例输出解读：
# 1,000,000 L1-dcache-load-misses / 100,000,000 L1-dcache-loads = 1% miss rate → 很好
# 10% miss rate → 有严重的 cache 局部性问题
```

---

## 七、复杂度与延迟参考表

| 操作 | 延迟（cycles） | 延迟（ns @ 3GHz） |
|------|--------------|-----------------|
| L1 命中 | 4 | 1.3 |
| L2 命中 | 12 | 4 |
| L3 命中 | 40 | 13 |
| DRAM 访问 | 200 | 67 |
| DRAM 访问（含 TLB miss） | 400+ | 133+ |
| 磁盘 SSD | — | ~100,000 |

---

## 八、运行实验

```bash
cd module03_memory_cache
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
./phase01_cache_latency/latency_bench
```

预期输出（数字依硬件而异）：
```
=== Cache Latency Benchmark ===
[Sequential access]   size=   1KB  latency=  1.2 ns
[Sequential access]   size=  16KB  latency=  1.3 ns
[Sequential access]   size= 256KB  latency=  2.1 ns  <- L2 boundary
[Sequential access]   size=   4MB  latency= 10.5 ns  <- L3 boundary
[Sequential access]   size=  64MB  latency= 55.3 ns  <- DRAM
[Random access]       size=   1KB  latency=  2.1 ns
[Random access]       size=  16KB  latency=  4.8 ns
[Random access]       size= 256KB  latency= 12.3 ns
[Random access]       size=   4MB  latency= 38.7 ns
[Random access]       size=  64MB  latency= 62.1 ns  <- 真实 DRAM 延迟
```

随机访问在大 size 时显著高于顺序访问，说明预取器对随机访问无效。
