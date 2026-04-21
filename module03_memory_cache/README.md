# Module 03 — 内存与缓存优化：从硬件到代码的系统性指南

## 模块简介

本模块深入探讨现代 CPU 缓存系统的工作原理，并通过 7 个实验性项目展示如何将这些原理转化为高性能 C++ 代码。

**核心主题**：在软件层面理解并优化 CPU 缓存、内存带宽、分支预测和数据预取，将程序从"内存墙受限"提升到"接近计算受限"。

**技能层次**：适合具备 C++ 基础，希望深入理解系统性能的工程师。

---

## 目录

1. [为什么缓存优化如此重要](#一为什么缓存优化如此重要)
2. [模块整体架构](#二模块整体架构)
3. [各实验快速参考](#三各实验快速参考)
4. [核心概念速查表](#四核心概念速查表)
5. [性能优化全景图](#五性能优化全景图)
6. [构建与运行](#六构建与运行)
7. [学习路径建议](#七学习路径建议)
8. [工具参考](#八工具参考)

---

## 一、为什么缓存优化如此重要

### 1.1 现代 CPU 的"内存墙"

```
CPU 性能演进（1980~2020）：
  处理器频率：10 MHz → 4 GHz        （提升 400×）
  内存延迟：  ~100 ns → ~65 ns      （仅改善 1.5×）

频率与内存的差距不断扩大：
  1980年代：CPU 速度 ≈ 内存速度（无需缓存）
  2000年代：CPU 比内存快 10~50 倍（一级缓存必须）
  2020年代：CPU 比内存快 200+ 倍（多级缓存必须）

"内存墙"（Memory Wall）：
  程序运行时，90% 的时间可能在等待内存数据，而非进行实际计算。
  突破内存墙 = 提高缓存命中率 = 提升程序实际性能。
```

### 1.2 性能差异的量级

```
实际测量的性能差距（本模块实验中的典型数据）：

Phase01 - 随机 vs 顺序访问（64MB 数据集）：
  随机访问：65 ns/次（DRAM 延迟）
  顺序访问：8 ns/次（预取器隐藏延迟）
  差距：8×

Phase02 - 矩阵乘法（N=256）：
  朴素版：145 ms（大量 DRAM 访问）
  分块版：24 ms（工作集在 L1 内）
  差距：6×

Phase03 - AoS vs SoA（N=1M 粒子）：
  AoS 更新位置：8 ms
  SoA 更新位置：2 ms
  差距：4×（cache 效率 + SIMD 向量化）

Phase04 - False Sharing（4 线程）：
  Packed counters：2850 ms
  Padded counters：186 ms
  差距：15×

Phase06 - 分支预测（N=100K × 1000 reps）：
  随机数据有分支：578 ms
  无分支版本：149 ms
  差距：4×

Phase07 - 链表软件预取（N=1M 节点）：
  无预取：85 ms
  有预取：29 ms
  差距：3×
```

---

## 二、模块整体架构

```mermaid
graph TD
    subgraph "硬件基础（必先理解）"
        P01["Phase 01\n缓存层级与延迟\nL1/L2/L3/DRAM\nMESI协议\n指针追踪"]
    end

    subgraph "数据访问优化"
        P02["Phase 02\n空间/时间局部性\n矩阵转置\n分块优化\n循环变换"]
        P03["Phase 03\nAoS vs SoA\n缓存有效载荷\nSIMD友好布局"]
        P05["Phase 05\n内存对齐\n结构体Padding\nalignas/alignof"]
    end

    subgraph "多核与并发"
        P04["Phase 04\nFalse Sharing\nMESI协议(多核)\ncache line填充"]
    end

    subgraph "高级优化"
        P06["Phase 06\n分支预测\n无分支编程\ncmov/setge"]
        P07["Phase 07\n软件预取\n__builtin_prefetch\nNT存储"]
    end

    P01 --> P02
    P01 --> P03
    P01 --> P04
    P01 --> P05
    P02 --> P07
    P03 --> P06
    P04 --> P05

    style P01 fill:#ff9999
    style P02 fill:#ffcc99
    style P03 fill:#ffcc99
    style P04 fill:#ffff99
    style P05 fill:#ffcc99
    style P06 fill:#99ff99
    style P07 fill:#99ff99
```

---

## 三、各实验快速参考

### Phase 01 — 缓存层级与延迟测量

**文件**：`phase01_cache_latency/latency_bench.cpp`

**核心技术**：指针追踪（Pointer Chasing）

```
方法：Fisher-Yates 随机置换 → 构建随机链（每次加载依赖上次结果）
效果：打败硬件预取器，测量真实缓存延迟

典型结果（按数据集大小）：
  1KB  → L1 Cache  → 随机 ~2 ns，顺序 ~0.9 ns
  64KB → L2 Cache  → 随机 ~12 ns，顺序 ~1.2 ns
  1MB  → L3 Cache  → 随机 ~39 ns，顺序 ~2.1 ns
  64MB → DRAM      → 随机 ~65 ns，顺序 ~8 ns
```

**关键代码**：
```cpp
idx = chain[idx];  // 串行化 load，无法流水线化
```

**详细文档**：[phase01_cache_latency/README.md](phase01_cache_latency/README.md)

---

### Phase 02 — 空间/时间局部性

**文件**：`phase02_locality/matrix.cpp`

**核心技术**：循环分块（Cache Blocking/Tiling）

```
转置优化（N=1024）：
  朴素：列写入，每次 cache miss → ~12 ms
  分块：32×32 子块在 L1 内 → ~3 ms，加速 ~4×

乘法优化（N=256）：
  朴素：B 矩阵列访问 → ~145 ms
  分块（i→k→j 顺序）：B 行访问 + 子块驻留 L1 → ~24 ms，加速 ~6×
```

**关键参数**：`BLOCK = 32`（3×32²×4 = 12 KB < L1 32 KB）

**详细文档**：[phase02_locality/README.md](phase02_locality/README.md)

---

### Phase 03 — AoS vs SoA

**文件**：`phase03_aos_soa/particles.cpp`

**核心技术**：数据布局优化

```
粒子系统（N=1M，更新 x/y/z 位置）：

AoS（32字节/粒子，使用6/8字段）：
  cache 有效载荷 = 75%
  步长 32B，不利于向量化

SoA（字段分离数组）：
  cache 有效载荷 = 100%（只加载需要的字段）
  步长 4B，自动向量化为 AVX2

加速比：~4×（cache 效率 + SIMD）
```

**详细文档**：[phase03_aos_soa/README.md](phase03_aos_soa/README.md)

---

### Phase 04 — False Sharing

**文件**：`phase04_false_sharing/false_sharing.cpp`

**核心技术**：Cache Line 填充（Padding）

```
4 线程，各自递增独立计数器，100M 次：

PackedCounter（8 字节）：
  8 个 counter 在同一 cache line → 持续 MESI 乒乓
  耗时：~2850 ms

PaddedCounter（64 字节，alignas(64)）：
  每个 counter 独占一个 cache line → 无竞争
  耗时：~186 ms

加速比：~15×
```

**关键代码**：
```cpp
struct alignas(64) PaddedCounter {
    volatile long value;
    char pad[56];  // 填充到 64 字节
};
```

**详细文档**：[phase04_false_sharing/README.md](phase04_false_sharing/README.md)

---

### Phase 05 — 内存对齐

**文件**：`phase05_alignment/alignment.cpp`

**核心技术**：结构体布局优化

```
Bad 结构体（char + int + char）：
  sizeof = 12 字节，浪费 6 字节（50%）

Good 结构体（int + char + char + short，大→小排序）：
  sizeof = 8 字节，零浪费

Packed 结构体（__attribute__((packed))）：
  sizeof = 6 字节，但 int 未对齐（性能惩罚 2×）

访问速度对比（N=10M）：
  对齐访问：12 ms
  未对齐访问：24 ms  （2× 慢）
```

**详细文档**：[phase05_alignment/README.md](phase05_alignment/README.md)

---

### Phase 06 — 分支预测

**文件**：`phase06_branch_prediction/branch_bench.cpp`

**核心技术**：无分支编程（Branchless Programming）

```
条件求和（N=100K，REPS=1000）：

排序数组 + 分支：120 ms（预测器学会规律，接近 100% 准确）
随机数组 + 分支：578 ms（50% miss，每次 ~15 cycles 惩罚）
随机数组 + 无分支（x * (x>=128)）：149 ms
随机数组 + 三元运算符（cmov）：145 ms

结论：无分支代码对随机数据快 4×
```

**关键代码**：
```cpp
sum += x * (x >= 128);         // 无分支：乘以 0 或 1
sum += (x >= 128) ? x : 0;     // 三元（编译器生成 cmov）
```

**详细文档**：[phase06_branch_prediction/README.md](phase06_branch_prediction/README.md)

---

### Phase 07 — 软件预取

**文件**：`phase07_prefetch/prefetch_demo.cpp`

**核心技术**：`__builtin_prefetch`

```
随机链表遍历（N=1M，64字节节点，随机堆内存顺序）：

无预取：85 ms（每次 p->next 都是 DRAM miss，200 cycles 等待）
有预取（DIST=20）：29 ms（提前 20 步预取，延迟被隐藏）

加速比：~3×

最优预取距离 = DRAM延迟(cycles) / 处理时间(cycles/节点)
             = 200 / 5 ≈ 40（代码中 DIST=20 略保守）
```

**关键代码**：
```cpp
__builtin_prefetch(prefetch_p, 0, 1);  // 提前 20 步预取到 L2
prefetch_p = prefetch_p->next;
```

**详细文档**：[phase07_prefetch/README.md](phase07_prefetch/README.md)

---

## 四、核心概念速查表

### 4.1 缓存延迟参考

| 层级 | 大小 | 延迟（cycles） | 延迟（ns @ 3GHz） | 带宽 |
|------|------|--------------|-----------------|------|
| L1 D-Cache | 32~48 KB | 4~5 | 1~2 | ~1 TB/s |
| L2 Cache | 256 KB~1 MB | 12~14 | 4~5 | ~500 GB/s |
| L3 Cache | 8~64 MB | 30~50 | 10~17 | ~200 GB/s |
| DRAM | 8~128 GB | 200~300 | 65~100 | ~50 GB/s |

### 4.2 常见性能陷阱与修复

| 陷阱 | 检测方法 | 修复方案 | 典型加速 |
|------|---------|---------|---------|
| Cache Miss（列访问） | `perf stat -e LLC-load-misses` | 循环交换/分块 | 3~10× |
| False Sharing | `perf c2c` / HITM 计数器 | `alignas(64)` + pad | 5~20× |
| 结构体 Padding 浪费 | `pahole` | 成员大→小排序 | 1.1~2× |
| 未对齐访问 | 运行 alignment.cpp | 避免 `packed` | 1.5~3× |
| 分支预测失败 | `perf stat -e branch-misses` | 无分支/数据排序 | 2~5× |
| 链表遍历延迟 | `perf stat -e LLC-load-misses` | `__builtin_prefetch` | 2~4× |

### 4.3 分块大小选择

```
原则：三个工作集子块同时在 L1 内

BLOCK ≤ √(L1_size × 0.8 / (3 × element_size))

L1 = 32 KB，float（4B）：BLOCK ≤ 46 → 取 32
L1 = 48 KB，float（4B）：BLOCK ≤ 56 → 取 32 或 64
L1 = 32 KB，double（8B）：BLOCK ≤ 32 → 取 32
```

### 4.4 无分支编程模式

```cpp
// 乘法替代 if
result += value * (int)condition;

// 三元（编译器生成 cmov）
result += condition ? value : 0;

// 位掩码
int mask = -(condition != 0);   // 全 1 或全 0
result += value & mask;

// std::min/max（通常生成 cmov）
int clamped = std::max(lo, std::min(value, hi));
```

---

## 五、性能优化全景图

### 5.1 优化优先级（以性能收益排序）

```mermaid
graph LR
    subgraph "优先修复（高收益）"
        A["False Sharing\n5~20×\nPhase04"]
        B["Cache Miss（列访问）\n3~10×\nPhase02"]
        C["分支预测失败\n3~5×\nPhase06"]
    end
    subgraph "中等收益"
        D["AoS→SoA\n2~4×\nPhase03"]
        E["链表预取\n2~4×\nPhase07"]
    end
    subgraph "锦上添花"
        F["结构体对齐\n1.1~2×\nPhase05"]
        G["硬件预取优化\n1.1~1.5×"]
    end
    A --> D
    B --> E
    C --> F
```

### 5.2 决策流程

```
步骤 1：测量（不要猜测）
  perf stat：总体指标
  perf record：热点定位
  perf c2c：false sharing 检测

步骤 2：识别瓶颈类型
  LLC-load-misses 高 → cache miss 问题（Phase01/02/03）
  HITM 高 → false sharing（Phase04）
  branch-misses 高 → 分支预测失败（Phase06）
  CPU 空转（stalls） → 内存延迟（Phase07）

步骤 3：选择优化方案
  列访问 → 循环交换/分块（Phase02）
  AoS 低效 → SoA 布局（Phase03）
  多线程写相邻数据 → alignas(64)（Phase04）
  结构体大 → 重排序减少 padding（Phase05）
  随机分支 → 无分支或数据排序（Phase06）
  链表/树遍历 → 软件预取（Phase07）

步骤 4：验证改善
  重新运行 perf，确认目标计数器下降
  记录优化前后的数据
```

---

## 六、构建与运行

### 6.1 全部构建

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache

# 创建 build 目录并编译所有实验
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

### 6.2 单独运行各实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache/build

# Phase 01: 缓存延迟测量
./phase01_cache_latency/latency_bench

# Phase 02: 矩阵局部性
./phase02_locality/matrix_bench  # 或 matrix_demo，视 CMake 配置而定

# Phase 03: AoS vs SoA
./phase03_aos_soa/particles_bench

# Phase 04: False Sharing
./phase04_false_sharing/false_sharing_bench

# Phase 05: 对齐
./phase05_alignment/alignment_demo

# Phase 06: 分支预测
./phase06_branch_prediction/branch_bench

# Phase 07: 软件预取
./phase07_prefetch/prefetch_demo
```

### 6.3 使用 perf 运行

```bash
# 需要 root 或调整 perf_event_paranoid
echo 0 | sudo tee /proc/sys/kernel/perf_event_paranoid

# 完整 cache 分析
perf stat -e \
  L1-dcache-loads,L1-dcache-load-misses,\
  LLC-loads,LLC-load-misses,\
  branches,branch-misses \
  ./phase01_cache_latency/latency_bench

# False sharing 专项分析
sudo perf c2c record -ag -- ./phase04_false_sharing/false_sharing_bench
sudo perf c2c report
```

---

## 七、学习路径建议

### 7.1 入门路径（2~3 天）

```
Day 1:
  1. 阅读 Phase01 README，理解缓存层级和 MESI 协议
  2. 运行 latency_bench，观察随机 vs 顺序访问的延迟差
  3. 阅读 Phase05 README，理解结构体 padding 和对齐

Day 2:
  4. 阅读 Phase02 README，理解矩阵分块优化
  5. 运行 matrix_bench，观察分块的加速效果
  6. 修改 BLOCK 参数，找到最优分块大小

Day 3:
  7. 阅读 Phase04 README，理解 false sharing
  8. 运行 false_sharing_bench，观察 padding 的效果
  9. 用 perf c2c 验证 false sharing 的存在
```

### 7.2 进阶路径（再加 2~3 天）

```
Day 4:
  10. 阅读 Phase03 README，理解 AoS vs SoA
  11. 运行 particles_bench，观察 SoA 的加速
  12. 用 perf 分析 cache miss 和向量化

Day 5:
  13. 阅读 Phase06 README，理解分支预测
  14. 运行 branch_bench，对比排序/随机/无分支
  15. 用 g++ -S 查看 branchless 的汇编（确认 cmov）

Day 6:
  16. 阅读 Phase07 README，理解软件预取
  17. 运行 prefetch_demo，调整 PREFETCH_DISTANCE
  18. 理解 NT 存储的使用场景
```

### 7.3 实践建议

```
知识转化为技能的关键步骤：

1. 在自己的项目代码上运行 perf stat
   → 找出真实的 cache miss 热点

2. 用 pahole 检查项目中的关键结构体
   → 发现意外的 padding 浪费

3. 在代码 review 中增加对对齐和布局的检查
   → 从设计阶段避免性能问题

4. 对多线程代码用 perf c2c 扫描 false sharing
   → 特别关注全局计数器和共享数组

5. 在热循环中评估分支预测
   → 对数据依赖的条件考虑无分支替代
```

---

## 八、工具参考

### 8.1 分析工具

| 工具 | 用途 | 安装 |
|------|------|------|
| `perf stat` | 硬件计数器统计 | `linux-tools-generic` |
| `perf record/report` | 热点 profiling | 同上 |
| `perf c2c` | False sharing 检测 | `linux-tools-generic`（需 4.14+） |
| `pahole` | 结构体 padding 可视化 | `pahole` / `dwarves` |
| `valgrind cachegrind` | 软件缓存模拟 | `valgrind` |
| `Intel VTune` | 详细性能分析（Intel CPU） | 官网下载 |

### 8.2 编译选项

```bash
# 基础优化
g++ -O2 -march=native -std=c++17 ...

# 查看向量化报告
g++ -O2 -march=native -fopt-info-vec ...

# 生成汇编（Intel 语法）
g++ -O2 -march=native -S -masm=intel ...

# 包含调试信息（用于 perf 和 pahole）
g++ -O2 -g ...

# 禁用特定优化（对比实验）
g++ -O2 -fno-tree-vectorize    # 禁用向量化
g++ -O2 -fno-unroll-loops      # 禁用循环展开
```

### 8.3 perf 常用命令

```bash
# 统计计数器
perf stat -e event1,event2 ./program

# 常用事件列表
perf list | grep -E "cache|branch"

# 热点 profiling
perf record -g ./program
perf report

# False Sharing
sudo perf c2c record ./program
sudo perf c2c report

# 内存延迟分析（Intel）
perf mem record ./program
perf mem report
```

---

## 参考资料

- **What Every Programmer Should Know About Memory**（Ulrich Drepper，2007）
  最权威的内存和缓存系统教程
- **Gallery of Processor Cache Effects**（Igor Ostrovsky）
  生动的缓存效应示例
- **Agner Fog's Optimization Manuals**（agner.org/optimize）
  Intel/AMD 微架构的权威参考
- **Computer Architecture: A Quantitative Approach**（Patterson & Hennessy）
  体系结构教科书，缓存章节深入全面
- **Linux `perf` Wiki**（perf.wiki.kernel.org）
  perf 工具的官方文档

---

*模块导航：*
- Phase 01: [缓存层级与延迟测量](phase01_cache_latency/README.md)
- Phase 02: [空间/时间局部性](phase02_locality/README.md)
- Phase 03: [AoS vs SoA 数据布局](phase03_aos_soa/README.md)
- Phase 04: [False Sharing](phase04_false_sharing/README.md)
- Phase 05: [内存对齐与 Padding](phase05_alignment/README.md)
- Phase 06: [分支预测优化](phase06_branch_prediction/README.md)
- Phase 07: [软件预取](phase07_prefetch/README.md)
