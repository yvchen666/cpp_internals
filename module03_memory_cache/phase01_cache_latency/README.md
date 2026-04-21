# Phase 01 — 缓存层级与延迟测量：从硬件到代码的完整解析

## 目录

1. [为什么缓存是现代高性能编程的核心](#一为什么缓存是现代高性能编程的核心)
2. [CPU 缓存层级完整架构](#二cpu-缓存层级完整架构)
3. [Cache Line：64 字节的世界](#三cache-line64-字节的世界)
4. [缓存组织方式：组相联映射](#四缓存组织方式组相联映射)
5. [MESI 一致性协议](#五mesi-一致性协议)
6. [TLB：地址翻译的缓存](#六tlb地址翻译的缓存)
7. [指针追踪：测量真实延迟的利器](#七指针追踪测量真实延迟的利器)
8. [代码深度解析](#八代码深度解析)
9. [各级缓存延迟参考表](#九各级缓存延迟参考表)
10. [perf stat 实战：测量缓存命中率](#十perf-stat-实战测量缓存命中率)
11. [编译与运行实验](#十一编译与运行实验)
12. [常见误区与陷阱](#十二常见误区与陷阱)
13. [总结：缓存优化的核心原则](#十三总结缓存优化的核心原则)

---

## 一、为什么缓存是现代高性能编程的核心

冯·诺依曼架构的根本矛盾：**计算速度远超内存速度**。

以典型的 3 GHz 处理器为例：

| 操作 | 时间 |
|------|------|
| 执行一条 ALU 指令 | ~0.33 ns |
| L1 缓存命中 | ~1.3 ns |
| DRAM 访问 | ~65 ns |
| SSD 随机读 | ~100,000 ns |
| HDD 随机读 | ~10,000,000 ns |

**结论**：如果每条内存访问指令都直接打到 DRAM，CPU 将有 **99% 的时间**在等待数据，而不是计算。

缓存（Cache）是 CPU 芯片内部的快速 SRAM，用于保存最近使用的数据副本。程序运行的"内存墙"（Memory Wall）问题，本质上是缓存命中率的问题。

```
CPU 性能的核心公式：

CPI_effective = CPI_计算 + miss_rate × miss_penalty

若 miss_rate = 1%，miss_penalty = 200 cycles，CPI_计算 = 1：
CPI_effective = 1 + 0.01 × 200 = 3  →  性能损失 3x

若 miss_rate = 10%：
CPI_effective = 1 + 0.10 × 200 = 21 →  性能损失 21x
```

---

## 二、CPU 缓存层级完整架构

### 2.1 物理结构

```mermaid
graph TD
    subgraph "CPU Die"
        subgraph "Core 0"
            C0["执行单元\n(ALU/FPU/SIMD)"]
            L1I0["L1 I-Cache\n32 KB, 8路组相联\n4 cycles, 每核独占"]
            L1D0["L1 D-Cache\n32 KB, 8路组相联\n4 cycles, 每核独占"]
            L2_0["L2 Cache (MLC)\n256 KB, 4路组相联\n12 cycles, 每核独占"]
            C0 --> L1I0
            C0 --> L1D0
            L1I0 --> L2_0
            L1D0 --> L2_0
        end
        subgraph "Core 1"
            C1["执行单元"]
            L1I1["L1 I-Cache\n32 KB"]
            L1D1["L1 D-Cache\n32 KB"]
            L2_1["L2 Cache\n256 KB"]
            C1 --> L1I1
            C1 --> L1D1
            L1I1 --> L2_1
            L1D1 --> L2_1
        end
        L3["L3 Cache (LLC / Shared)\n8 ~ 32 MB, 16路组相联\n40 cycles, 所有核共享\n带 Snoop Filter"]
        L2_0 --> L3
        L2_1 --> L3
    end
    DRAM["DRAM (Main Memory)\n DDR4/DDR5: 8 ~ 64 GB\n 200 cycles (~65 ns)\n 带宽: 40~80 GB/s"]
    L3 --> DRAM
```

### 2.2 关键参数对照表（Intel Core i7 第12代 / AMD Ryzen 5000 系列）

| 层级 | 容量 | 组相联路数 | 访问延迟(cycles) | 访问延迟(ns) | 带宽 | 特性 |
|------|------|-----------|-----------------|-------------|------|------|
| L1 D-Cache | 32 / 48 KB | 8路 | 4~5 | 1~2 | 1 TB/s | 每核独占，VIPT |
| L1 I-Cache | 32 KB | 8路 | 4~5 | 1~2 | 1 TB/s | 每核独占 |
| L2 Cache | 256 KB ~ 1 MB | 4~8路 | 12~14 | 4~5 | 500 GB/s | 每核独占 |
| L3 Cache | 8~64 MB | 16路 | 30~50 | 10~16 | 200 GB/s | 所有核共享 |
| DRAM | 8~128 GB | — | 200~300 | 60~100 | 40~80 GB/s | 主存 |

> 注意：不同 CPU 型号参数差异较大，建议用 `lstopo` 或 `lscpu` 查看具体机器参数。

### 2.3 为什么有多级缓存？

速度与容量的矛盾：更快的 SRAM 需要更多晶体管且占用更大芯片面积。

```
L1 Cache 1 bit 需要 6 个晶体管（6T SRAM）
DRAM 1 bit 只需 1 个晶体管 + 1 个电容（1T1C DRAM）

→ L1 Cache 比 DRAM 贵约 100 倍/bit
→ 多级缓存是在速度与成本之间寻求最佳平衡的层次化方案
```

---

## 三、Cache Line：64 字节的世界

### 3.1 为什么是 64 字节？

Cache Line 是缓存与内存之间数据传输的**最小单位**。当 CPU 需要某个内存地址的数据时，它不会只取那 4 个字节，而是把包含该地址的整个 64 字节都取进来。

历史演进：
- 早期 CPU（80386）：16 字节
- Pentium Pro / P4：32 字节
- Core 2 至今 x86-64：**64 字节**
- ARM Cortex-A：64 字节（与 x86 相同）

选择 64 字节的原因：
1. **空间局部性**：程序通常顺序访问内存，取邻近数据有极高命中概率
2. **DRAM 总线宽度**：现代 DDR4 总线每次突发传输 64 字节，天然对齐
3. **平衡点**：更大（128 字节）会造成更多无效传输；更小（32 字节）带来更多 miss

### 3.2 Cache Line 内存布局

```
内存地址: 0x00  0x08  0x10  0x18  0x20  0x28  0x30  0x38
          ┌─────┬─────┬─────┬─────┬─────┬─────┬─────┬─────┐
Cache Line│ 8B  │ 8B  │ 8B  │ 8B  │ 8B  │ 8B  │ 8B  │ 8B  │  = 64 bytes
          └─────┴─────┴─────┴─────┴─────┴─────┴─────┴─────┘

若访问 arr[0]（int，4字节，地址 0x00）：
  → 加载整个 cache line（0x00 ~ 0x3F）
  → arr[1] ~ arr[15] 也随之进入 L1 Cache
  → 后续访问 arr[1]~arr[15] 均为 L1 命中，无需再取 DRAM
```

### 3.3 地址的三个组成部分

```
64位虚拟地址：
┌─────────────────────────────┬──────────────┬──────────┐
│        Tag（标签位）         │  Set Index   │  Offset  │
│         (高位)               │   (中间位)   │  (低6位) │
└─────────────────────────────┴──────────────┴──────────┘
                                                   └── log2(64) = 6 位
                                                       用于定位 cache line 内的字节
```

---

## 四、缓存组织方式：组相联映射

### 4.1 三种映射方式

```mermaid
graph LR
    subgraph "直接映射 (Direct Mapped)"
        M1["内存地址"] -->|"取模"| S1["固定 Cache 行"]
        note1["优点: 实现简单\n缺点: 冲突缺失严重"]
    end
    subgraph "全相联 (Fully Associative)"
        M2["内存地址"] -->|"比较所有Tag"| S2["任意 Cache 行"]
        note2["优点: 无冲突缺失\n缺点: 比较电路复杂"]
    end
    subgraph "N路组相联 (N-way Set-Associative)"
        M3["内存地址"] -->|"Set Index"| S3["组(Set)"]
        S3 -->|"比较N个Tag"| S4["N路中任一"]
        note3["折中方案: 工业标准"]
    end
```

### 4.2 N路组相联详解

以 L1 D-Cache（32 KB, 8路组相联）为例：

```
总大小   = 32 KB = 32768 bytes
Cache Line = 64 bytes
路数(ways) = 8
组数(sets) = 32768 / (64 × 8) = 64 组

地址映射：
  Offset  = 地址[5:0]   (6位, 0~63)
  Set     = 地址[11:6]  (6位, 0~63)
  Tag     = 地址[63:12] (52位)

查找过程：
  1. 用 Set Index 选中对应的组（64分之1）
  2. 同时比较该组内 8 个 Way 的 Tag
  3. 命中 → 返回数据；未命中 → 去 L2
```

```
┌─────────────────────────────────────────────────────────────┐
│                  L1 Cache (8路组相联)                         │
│  Set 0:  [Way0 Tag|Data] [Way1 Tag|Data] ... [Way7 Tag|Data] │
│  Set 1:  [Way0 Tag|Data] [Way1 Tag|Data] ... [Way7 Tag|Data] │
│  ...                                                          │
│  Set 63: [Way0 Tag|Data] [Way1 Tag|Data] ... [Way7 Tag|Data] │
└─────────────────────────────────────────────────────────────┘
```

### 4.3 组相联冲突缺失（Conflict Miss）

```cpp
// 危险代码：步长恰好等于 Cache 大小，导致所有访问映射到同一组
const int STRIDE = 4096;  // 4 KB = L1 Cache 大小 / 8路
float a[STRIDE], b[STRIDE], c[STRIDE];  // 三者 Set Index 相同！

for (int i = 0; i < N; i++) {
    c[i % STRIDE] = a[i % STRIDE] + b[i % STRIDE];  // 冲突 miss
}
```

---

## 五、MESI 一致性协议

### 5.1 MESI 四个状态

在多核系统中，同一块内存可能被多个核心的缓存持有。MESI 协议保证缓存一致性：

| 状态 | 英文 | 含义 | 是否独占 | 数据与DRAM一致？ |
|------|------|------|---------|----------------|
| **M** | Modified | 已修改，仅本核持有，DRAM已过期 | 是 | 否（必须写回） |
| **E** | Exclusive | 未修改，仅本核持有 | 是 | 是 |
| **S** | Shared | 未修改，多核持有 | 否 | 是 |
| **I** | Invalid | 无效，数据已过期 | — | — |

### 5.2 MESI 状态转换图

```mermaid
stateDiagram-v2
    [*] --> I : 初始状态
    I --> E : 本核读取（其他核无此行）
    I --> S : 本核读取（其他核也有此行）
    I --> M : 本核写入（其他核无此行）
    E --> M : 本核写入
    E --> S : 其他核读取
    S --> I : 其他核写入（本核收到Invalidate）
    S --> M : 本核写入（先广播 Invalidate）
    M --> I : 其他核读/写（先写回DRAM）
    M --> S : 其他核读取（先写回DRAM，变为Shared）
```

### 5.3 MESI 与 False Sharing 的关系

```
时间线：Core 0 和 Core 1 交替写同一 Cache Line

t=0: Core0 写 counter[0] → 状态变为 M（Modified）
t=1: Core1 写 counter[1] → 发送 Invalidate → Core0 Cache Line 变 I
                          → Core1 重新获取 Cache Line（DRAM读）→ 变 M
t=2: Core0 写 counter[0] → 发送 Invalidate → Core1 Cache Line 变 I
                          → Core0 重新获取 Cache Line（DRAM读）→ 变 M
t=3: ...（持续乒乓）

虽然 counter[0] 和 counter[1] 是不同变量，但它们在同一 Cache Line 内，
导致核心之间频繁争抢同一 Cache Line 的所有权。这就是 False Sharing。
```

### 5.4 MESIF 和 MOESI 扩展

- **MESIF**（Intel）：增加 **F（Forward）** 状态，允许一个 Shared 核直接转发数据给另一个请求核，无需经过 DRAM
- **MOESI**（AMD）：增加 **O（Owned）** 状态，Owned 核可以提供数据给其他核而无需写回 DRAM

---

## 六、TLB：地址翻译的缓存

### 6.1 虚拟地址翻译的代价

程序使用虚拟地址，但缓存和 DRAM 使用物理地址。每次内存访问都需要地址翻译（通过页表）。

```
完整的内存访问流程（无 TLB 情况）：

虚拟地址 → 页表遍历（4级页表 = 4次内存访问）→ 物理地址 → Cache/DRAM

4次额外内存访问 × 200 cycles = 800 cycles额外开销！
```

### 6.2 TLB 结构

TLB（Translation Lookaside Buffer）是页表的缓存：

| 层级 | 条目数 | 覆盖范围（4KB页） | 延迟 |
|------|--------|----------------|------|
| L1 ITLB | 128 条 | 512 KB | 0 cycles（与L1并行） |
| L1 DTLB | 64 条 | 256 KB | 0 cycles |
| L2 TLB | 1536 条 | 6 MB | ~7 cycles |
| 大页TLB | 32 条 | 64 MB（2MB页） | — |

### 6.3 TLB Miss 的代价

```
TLB Miss 处理：
  1. 硬件页表遍历（Page Table Walk）
  2. 4级页表各一次内存访问（PML4→PDPT→PD→PT）
  3. 每次访问可能触发 L1/L2/L3/DRAM Miss

最坏情况：4 × 200 cycles = 800 cycles

大页（Huge Page，2MB）的价值：
  - 4KB 页：1GB 数据需要 262144 个 TLB 条目
  - 2MB 页：1GB 数据只需 512 个 TLB 条目
  - HugePage 将 TLB miss 率降低 ~500 倍
```

### 6.4 启用大页

```bash
# 查看当前 hugepage 配置
cat /proc/meminfo | grep Huge

# 临时分配 512 个 2MB hugepage
echo 512 > /proc/sys/vm/nr_hugepages

# 代码中使用 mmap 分配大页
void* buf = mmap(nullptr, size, PROT_READ|PROT_WRITE,
                 MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB, -1, 0);
```

---

## 七、指针追踪：测量真实延迟的利器

### 7.1 为什么普通计时无法测量缓存延迟？

**硬件预取器**（Hardware Prefetcher）是测量的最大障碍：

```
CPU 内部的预取器类型：
1. 流式预取器（Stride Prefetcher）：检测固定步长访问，提前加载
   例: arr[0], arr[1], arr[2], ... → 检测步长=1 → 提前加载 arr[i+N]

2. 相邻 Cache Line 预取器（Adjacent Cache Line Prefetcher）：
   访问 Cache Line N 时，自动预取 Cache Line N+1

3. IP-based 预取器：基于指令地址的历史模式预测

顺序访问 arr[] → 预取器全程命中 → 测到的是带宽，不是延迟！
```

### 7.2 指针追踪的工作原理

```
思路：每次访问的下一个地址，由当前访问的数据决定（数据依赖）

Fisher-Yates 随机置换：
  初始: buf = [0, 1, 2, 3, 4, 5, ...]
  打乱: buf = [47, 12, 83, 5, 31, ...]

访问链：
  idx = 0
  idx = buf[0]  = 47   ← 加载 buf[0]，得到下一个地址 47
  idx = buf[47] = 12   ← 加载 buf[47]，得到下一个地址 12
  idx = buf[12] = 83   ← 加载 buf[12]，得到下一个地址 83
  ...

关键性质：
  - 每次 load 的地址依赖上一次 load 的结果
  - CPU 无法预测下一个地址，预取器完全失效
  - 真实反映该数据大小下的内存访问延迟
```

```mermaid
flowchart LR
    A["buf[0] = 47\n(地址 0x000)"] -->|"下一步访问地址 0x178"| B["buf[47] = 12\n(地址 0x178)"]
    B -->|"下一步访问地址 0x060"| C["buf[12] = 83\n(地址 0x060)"]
    C -->|"下一步访问地址 0x29C"| D["buf[83] = ...\n(地址 0x29C)"]
    D --> E["..."]

    style A fill:#ff9999
    style B fill:#ffcc99
    style C fill:#ffff99
    style D fill:#99ff99
```

### 7.3 串行化的关键

```cpp
// 关键代码（来自 latency_bench.cpp 第 39 行）
idx = chain[idx];  // 串行化 load — 无法流水线化

// 汇编等价（Intel 语法）:
//   mov rax, [rdi + rax*8]   ; rax 既是索引又是结果 → 数据依赖链
//
// 这条指令的完成必须等待上一条的结果
// CPU 无法乱序执行，每次访问都必须等待完整的内存延迟
```

---

## 八、代码深度解析

### 8.1 `build_random_chain`：构建随机置换链

```cpp
static void build_random_chain(std::vector<size_t>& buf) {
    size_t n = buf.size();
    // 第一步：初始化为 [0, 1, 2, ..., n-1]
    for (size_t i = 0; i < n; i++) buf[i] = i;

    // 第二步：Fisher-Yates 洗牌算法（O(n) 均匀随机置换）
    std::mt19937_64 rng(42);           // 固定种子，结果可重现
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = rng() % (i + 1);   // j ∈ [0, i]
        std::swap(buf[i], buf[j]);
    }
    // 结果：buf 是 [0..n-1] 的随机置换
    // 将 buf 作为链：从 buf[0] 开始，遍历 buf[buf[0]], buf[buf[buf[0]]], ...
    // Fisher-Yates 保证恰好形成一个覆盖所有元素的单一环
}
```

注意：Fisher-Yates 不保证结果是单一环（single cycle），但作为延迟测量已经足够（每个元素恰好被访问一次）。

### 8.2 `chase`：串行指针追踪

```cpp
static double chase(std::vector<size_t>& chain, size_t iters) {
    size_t idx = 0;
    auto t0 = Clock::now();
    for (size_t i = 0; i < iters; i++) {
        idx = chain[idx];  // 数据依赖，无法乱序
    }
    auto t1 = Clock::now();

    // 关键：防止编译器优化掉整个循环（Dead Code Elimination）
    if (idx == 0xDEADBEEF) std::cout << idx;

    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return ns / iters;  // 每次访问的平均延迟
}
```

**防止 DCE（Dead Code Elimination）的技巧**：
- `if (idx == 0xDEADBEEF)` 永远不会执行，但编译器无法在编译期确定这一点
- 因此编译器必须保留 `idx` 的计算，进而保留整个循环

### 8.3 `sequential_scan`：测量顺序访问（预取器辅助）

```cpp
static double sequential_scan(std::vector<size_t>& buf, size_t iters) {
    volatile size_t sum = 0;   // volatile 防止编译器优化掉循环
    auto t0 = Clock::now();
    for (size_t it = 0; it < iters; it++) {
        for (size_t i = 0; i < buf.size(); i += 8) {  // stride = 8 * 8B = 64B = 1 cache line
            sum += buf[i];
        }
    }
    // ...
}
```

步长 `i += 8`：每次跳过 8 个 `size_t`（8×8=64字节），恰好是一个 cache line。
这样每次访问都触发不同 cache line 的加载，但仍然是顺序的（预取器可以预测）。

### 8.4 缓存大小推断逻辑

```cpp
// 根据数据集大小推断数据位于哪级缓存
const char* loc = "DRAM";
if (sz <= 32*1024)          loc = "L1 Cache";   // < 32 KB → L1
else if (sz <= 256*1024)    loc = "L2 Cache";   // 32~256 KB → L2
else if (sz <= 8*1024*1024) loc = "L3 Cache";   // 256 KB~8 MB → L3
// > 8 MB → DRAM
```

---

## 九、各级缓存延迟参考表

### 9.1 延迟数据（3 GHz CPU 典型值）

| 位置 | 延迟（cycles） | 延迟（ns） | 备注 |
|------|--------------|-----------|------|
| 寄存器 | 0 | 0 | CPU 内部 |
| L1 D-Cache 命中 | 4~5 | 1.3~1.7 | 64 KB/核，VIPT |
| L1 I-Cache 命中 | 4~5 | 1.3~1.7 | 指令缓存 |
| L2 Cache 命中 | 12~14 | 4~5 | 256 KB ~ 1 MB/核 |
| L3 Cache 命中 | 30~50 | 10~17 | 共享，有争用 |
| DRAM 命中（TLB 热）| 200~300 | 65~100 | DDR4-3200 |
| DRAM（TLB miss） | 400~600 | 130~200 | 需页表遍历 |
| NUMA 远程 DRAM | 500~700 | 165~235 | 跨 socket |
| NVMe SSD | — | ~100,000 | 10万 ns = 0.1 ms |
| SATA SSD | — | ~500,000 | 0.5 ms |
| HDD | — | ~10,000,000 | 10 ms |

### 9.2 带宽数据

| 层级 | 读带宽 | 写带宽 |
|------|--------|--------|
| L1 Cache | ~1 TB/s | ~1 TB/s |
| L2 Cache | ~400 GB/s | ~400 GB/s |
| L3 Cache | ~200 GB/s | ~150 GB/s |
| DRAM（DDR4-3200 双通道） | ~50 GB/s | ~50 GB/s |
| DRAM（DDR5-4800 双通道） | ~76 GB/s | ~76 GB/s |

### 9.3 延迟可视化（对数坐标）

```
ns:    1        10       100     1,000   10,000  100,000
       |         |         |       |        |       |
L1     ●─────
L2              ●─────
L3                        ●─────
DRAM                               ●─────
NVMe                                        ●──────────────
HDD                                                    ●───────────→
```

---

## 十、perf stat 实战：测量缓存命中率

### 10.1 基础用法

```bash
# 编译（开启优化，关闭 ASLR 以减少噪声）
g++ -O2 -march=native -o latency_bench latency_bench.cpp

# 基础性能计数器
perf stat ./latency_bench

# 示例输出：
# Performance counter stats for './latency_bench':
#    12,345,678      cache-references          # L3 访问总次数
#     9,876,543      cache-misses              # L3 miss 次数
#                                              # miss率 = 9876543/12345678 = 80%
#   100,000,000      instructions
#    50,000,000      cycles
```

### 10.2 详细缓存分析

```bash
# 分级缓存统计
perf stat -e \
  L1-dcache-loads,L1-dcache-load-misses,\
  L1-dcache-stores,\
  LLC-loads,LLC-load-misses,\
  dTLB-loads,dTLB-load-misses \
  ./latency_bench

# 解读指标含义：
# L1-dcache-load-misses / L1-dcache-loads = L1 miss 率
# 正常程序：< 1%
# 有问题的程序：> 5%

# LLC-load-misses / LLC-loads = L3 miss 率（直接打到 DRAM 的比例）
# 正常程序：< 10%
# 内存密集型：可能高达 50%+
```

### 10.3 perf record + 热点分析

```bash
# 采样记录（找到 cache miss 热点代码）
perf record -e cache-misses:u -g ./latency_bench

# 查看报告
perf report --stdio

# 火焰图（需要 FlameGraph 工具）
perf script | stackcollapse-perf.pl | flamegraph.pl > cache_miss.svg
```

### 10.4 读懂 perf 输出：一个真实案例

```
Performance counter stats for './latency_bench':

    1,024,000,000    L1-dcache-loads
       52,428,800    L1-dcache-load-misses     #    5.12% of all L1 dcache hits
       52,428,800    LLC-loads
       39,321,600    LLC-load-misses           #   75.00% of all LL-cache hits

解读：
- L1 miss 率 5.12%：中等，可以优化
- LLC miss 率 75%：非常高！大量数据去了 DRAM
- 这正是 64MB 随机访问（pointer chasing）的预期结果
- 对比：顺序访问相同大小数据，LLC miss 率应 < 5%
```

### 10.5 Intel VTune 等效分析

```bash
# 使用 Intel PCM（Performance Counter Monitor）
pcm-memory.x 1    # 每秒输出内存带宽

# 输出示例：
# System Memory Throughput: 28.3 GB/s Read, 5.1 GB/s Write
# Core 0: L2→L3 bandwidth: 12.4 GB/s
# Core 0: L3→DRAM bandwidth: 18.7 GB/s
```

---

## 十一、编译与运行实验

### 11.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase01_cache_latency -j$(nproc)
```

或直接编译：

```bash
g++ -O2 -march=native -std=c++17 \
    phase01_cache_latency/latency_bench.cpp \
    -o latency_bench
```

### 11.2 运行与预期输出

```bash
./latency_bench
```

预期输出（Intel Core i7-12700K @ 3.6 GHz，32 KB L1 / 256 KB L2 / 25 MB L3）：

```
=== Cache Latency Benchmark (pointer chasing) ===
Each element is size_t (8 bytes); chain covers entire buffer.

Size        Random(ns)    Seq(ns)  Likely location
------------------------------------------------------------
   1KB           2.15        0.89  L1 Cache
   4KB           2.31        0.92  L1 Cache
  16KB           3.47        0.95  L1 Cache
  64KB          12.43        1.21  L2 Cache
 256KB          14.82        1.38  L2 Cache
   1MB          38.91        2.15  L3 Cache
   4MB          41.23        3.47  L3 Cache
  16MB          62.54        5.81  DRAM
  64MB          65.12        8.23  DRAM

Key insight:
  Random latency jumps at cache boundaries (L1→L2→L3→DRAM).
  Sequential latency stays low due to hardware prefetcher.
  The gap between random and sequential = prefetcher effectiveness.
```

### 11.3 结果分析

```
关键观察点：

1. L1→L2 跳变（16KB → 64KB）：
   Random: 3.47 → 12.43 ns（约 3.6× 增加）
   反映 L2 vs L1 的延迟差距（约 12/4 = 3倍）

2. L2→L3 跳变（256KB → 1MB）：
   Random: 14.82 → 38.91 ns（约 2.6× 增加）

3. L3→DRAM 跳变（4MB → 16MB）：
   Random: 41.23 → 62.54 ns（约 1.5× 增加）
   （L3 命中率随大小下降，不是突变）

4. 顺序访问全程极低延迟：
   64MB 顺序访问仍只有 8.23 ns（vs 随机 65 ns）
   = 预取器将延迟降低了 8×！

5. 随机访问的 DRAM 值（~65 ns）与内存规格匹配：
   DDR4-3200: tRCD + tCL ≈ 15+15 = 30 cycles ≈ 65 ns @ 3.2 GHz
```

### 11.4 实验变体

```bash
# 禁用硬件预取器（仅在支持 MSR 写入的系统上）
# 0x1A4: Hardware Prefetcher Control Register
sudo wrmsr -a 0x1a4 0xf  # 禁用所有预取器
./latency_bench
sudo wrmsr -a 0x1a4 0x0  # 重新启用

# 对比：禁用预取器后，顺序访问延迟应接近随机访问
```

---

## 十二、常见误区与陷阱

### 12.1 循环迭代次数不足

```cpp
// 错误：iters 太少，计时误差大
double bad_bench(size_t* arr, size_t n) {
    size_t idx = 0;
    for (size_t i = 0; i < 100; i++)   // 仅 100 次！计时噪声 > 信号
        idx = arr[idx];
    // ...
}

// 正确：迭代次数 × 每次延迟 ≥ 1ms（减少计时误差）
// 对于 DRAM（65ns）：至少需要 1ms / 65ns ≈ 15000 次迭代
```

### 12.2 忘记 Warm-up

```cpp
// 错误：第一次运行数据可能在 DRAM（OS 刚分配页面）
double result = chase(chain, iters);   // 第一次结果不准

// 正确：先 warm-up，再测量
chase(chain, 1000);        // warm-up：让数据进入缓存（对于小 buffer）
double result = chase(chain, iters);
```

### 12.3 忘记 volatile/防 DCE

```cpp
// 错误：编译器可能删除整个循环（结果不被使用）
long sum = 0;
for (int i = 0; i < N; i++) sum += arr[i];
// 如果 sum 之后没有被使用，O2 会删除此循环！

// 正确方法 1：volatile
volatile long sum = 0;

// 正确方法 2：DoNotOptimize（Google Benchmark 风格）
asm volatile("" : "+r"(sum));

// 正确方法 3：侧效应检查（代码中采用的方案）
if (sum == 0xDEADBEEF) std::cout << sum;
```

### 12.4 NUMA 影响

```cpp
// 在多 socket 系统上，内存分配在哪个 socket 影响延迟
// 默认：首次写入（first-touch policy）决定物理内存位置

// 问题：主线程分配内存，工作线程在另一个 socket 运行
// → 所有内存访问都是 NUMA 远程访问（+30~50% 延迟）

// 检测：
numactl --hardware      # 查看 NUMA 拓扑
numastat ./latency_bench  # 查看 NUMA 内存访问统计
```

---

## 十三、总结：缓存优化的核心原则

### 13.1 三大缓存缺失类型（3C Model）

| 类型 | 英文 | 原因 | 解决方法 |
|------|------|------|---------|
| 强制缺失 | Compulsory Miss | 首次访问，数据从未在缓存中 | 预取（prefetch） |
| 容量缺失 | Capacity Miss | 工作集超过缓存大小 | 分块（blocking/tiling） |
| 冲突缺失 | Conflict Miss | 多个数据映射到同一 cache 组 | 改变步长、数据填充 |

### 13.2 实践原则

```
原则 1: 保持工作集在 L1/L2 内
  → 矩阵分块、循环重排

原则 2: 顺序访问 > 随机访问
  → 数据结构设计（SoA > AoS for batch ops）

原则 3: 减少 Cache Line 内无用数据
  → 紧凑结构体、field reordering

原则 4: 避免 False Sharing（多线程）
  → Cache Line 对齐 + padding

原则 5: 用 perf 定位问题，而非猜测
  → perf stat / perf record / VTune
```

### 13.3 延迟层次的直觉

```
如果把 L1 Cache 访问（1ns）比作"从桌面上拿东西（1秒）"，那么：
  L2 Cache（4ns） = 从房间另一端拿（4秒）
  L3 Cache（13ns）= 从同楼层另一个房间拿（13秒）
  DRAM（65ns）    = 从楼外停车场拿（1分钟）
  SSD（100μs）    = 从城市另一端拿（1.2天）
  HDD（10ms）     = 从另一个国家拿（4个月）
```

理解了这个比例，你就永远不会轻视缓存 miss 的代价。

---

*下一章：[Phase 02 — 空间/时间局部性与矩阵分块优化](../phase02_locality/README.md)*
