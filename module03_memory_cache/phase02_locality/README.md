# Phase 02 — 空间局部性与时间局部性：矩阵访问优化实战

## 目录

1. [局部性原理：程序行为的基础规律](#一局部性原理程序行为的基础规律)
2. [空间局部性：缓存行的利用率](#二空间局部性缓存行的利用率)
3. [时间局部性：重用窗口分析](#三时间局部性重用窗口分析)
4. [矩阵转置：cache miss 的教科书案例](#四矩阵转置cache-miss-的教科书案例)
5. [矩阵乘法：三重循环的性能深渊](#五矩阵乘法三重循环的性能深渊)
6. [分块优化（Blocking/Tiling）](#六分块优化blockingtiling)
7. [代码深度解析](#七代码深度解析)
8. [循环变换技术全集](#八循环变换技术全集)
9. [流式访问 vs 随机访问：带宽对比](#九流式访问-vs-随机访问带宽对比)
10. [编译与运行实验](#十编译与运行实验)
11. [进阶：自动调优分块大小](#十一进阶自动调优分块大小)
12. [常见误区](#十二常见误区)
13. [总结](#十三总结)

---

## 一、局部性原理：程序行为的基础规律

**局部性原理**（Principle of Locality）是计算机体系结构中最重要的经验规律，也是缓存存在合理性的根本依据。

### 1.1 两种局部性

```
时间局部性（Temporal Locality）：
  近期访问过的数据，很可能在不久后被再次访问。
  例：循环变量 i、数组元素被多次读取

空间局部性（Spatial Locality）：
  访问某地址后，很可能接着访问其附近地址。
  例：遍历数组 arr[0], arr[1], arr[2], ...
```

### 1.2 局部性的量化

**重用距离**（Reuse Distance）：两次访问同一内存位置之间，访问了多少个**不同**内存地址。

```
重用距离 < L1 Cache 容量 → L1 命中（时间局部性好）
重用距离 < L2 Cache 容量 → L2 命中
重用距离 > L3 Cache 容量 → DRAM 访问（局部性差）
```

### 1.3 程序局部性的统计规律

```
工作负载研究（来自生产系统观察）：

指令访问：极强时间局部性（循环执行）
堆栈访问：极强时间局部性（函数调用帧）
数组顺序：强空间局部性
哈希表：弱空间局部性（散列分布）
链表：几乎无空间局部性（节点散布堆内存）
```

---

## 二、空间局部性：缓存行的利用率

### 2.1 有效载荷（Useful Payload）

每个 cache line 加载 64 字节，但程序可能只使用其中一部分：

```
Cache Line 有效载荷 = 实际使用字节数 / 64 字节

场景 1：顺序访问 int 数组
  每个 cache line 包含 16 个 int
  全部使用 → 有效载荷 = 100%

场景 2：每隔 16 个 int 访问一次（stride = 64 字节）
  每个 cache line 只使用 1 个 int
  有效载荷 = 4/64 = 6.25%  ← 极差

场景 3：AoS 结构，只访问 x 字段（8 个字段，每字段 4 字节）
  32 字节 struct，每个 cache line 含 2 个 struct
  只用 x（4 bytes）→ 有效载荷 = 8/64 = 12.5%
```

### 2.2 行优先 vs 列优先访问

C/C++ 数组是**行优先**（Row-Major）存储：

```
float A[4][4] 的内存布局：
地址:   0x00  0x04  0x08  0x0C | 0x10  0x14  0x18  0x1C | ...
元素:   A[0][0] A[0][1] A[0][2] A[0][3] | A[1][0] A[1][1] ...
                                          ^-- 换行，但地址连续！

行优先访问（A[i][j] 遍历 j）：
  A[0][0] → A[0][1] → A[0][2] → A[0][3] → A[1][0] → ...
  内存是连续的，每个 cache line 包含同一行的 16 个 float
  → Cache line 利用率 100%，空间局部性极好

列优先访问（A[i][j] 遍历 i）：
  A[0][0] → A[1][0] → A[2][0] → A[3][0] → A[4][0] → ...
  步长 = sizeof(float) × N = 4N 字节
  对于 N=1024：步长 = 4096 字节 = 64 个 cache line
  每次访问都是新的 cache line → Cache line 利用率 6.25%
```

### 2.3 访问步长与 cache miss 率的关系

```
步长（字节）  每次访问     Cache line  有效载荷
     4       连续 int     可复用 16x   100%
    16       每4个int      复用 4x      25%
    64       每个新CL      无复用        6.25%
  4096       跨越 64 CL   无复用        1.56%（且可能冲突）
```

---

## 三、时间局部性：重用窗口分析

### 3.1 矩阵乘法的重用分析

朴素矩阵乘法 `C[i][j] += A[i][k] * B[k][j]`，循环顺序 `i→j→k`：

```
三重循环顺序 i→j→k 的访问模式：

A[i][k]：固定 i，k 从 0 到 N-1
  → A 的第 i 行，顺序访问，良好的空间局部性

B[k][j]：固定 j，k 从 0 到 N-1
  → B 的第 j 列，步长 = N，非常糟糕！

C[i][j]：固定 i 和 j，在整个内层循环中不变
  → 极好的时间局部性（放寄存器里）
```

```mermaid
graph LR
    subgraph "A 矩阵访问（行扫描，好）"
        A1["A[i][0]"] --> A2["A[i][1]"] --> A3["A[i][2]"] --> A4["..."]
        style A1 fill:#99ff99
        style A2 fill:#99ff99
        style A3 fill:#99ff99
        style A4 fill:#99ff99
    end
    subgraph "B 矩阵访问（列跳跃，差）"
        B1["B[0][j]"] --> B2["B[1][j]"] --> B3["B[2][j]"] --> B4["..."]
        style B1 fill:#ff9999
        style B2 fill:#ff9999
        style B3 fill:#ff9999
        style B4 fill:#ff9999
    end
```

### 3.2 工作集（Working Set）分析

```
朴素矩阵乘法内层循环（固定 i, j）的工作集：
  A[i][*]：1行 × 4字节 × N = 4N 字节
  B[*][j]：N行 × 4字节 × 1 = 4N 字节（但步长 N！）
  C[i][j]：4字节（寄存器）

对 N=256（本代码中的 M 值）：
  A[i][*] = 1 KB → 在 L1 内
  B[*][j]：每次访问步长 1 KB → 每次都是新 cache line，且 B 矩阵总大小 256KB 超过 L1

B 的访问模式导致：对于 N=256 的矩阵（256KB），B 矩阵远大于 L1（32KB），
且访问模式为列跳跃，每次 B[k][j] 访问几乎必定缺失。
```

---

## 四、矩阵转置：cache miss 的教科书案例

### 4.1 朴素转置的 cache 行为分析

```cpp
// 朴素转置（matrix.cpp 第 20-24 行）
void transpose_naive(const float* A, float* B, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            B[j * n + i] = A[i * n + j];
    //     ^─列写（差）   ^─行读（好）
}
```

```
对 N=1024 的 float 矩阵（4 MB）：

读 A[i][j]（i 固定，j 递增）：行优先 → 顺序读 A
  每个 cache line 包含 16 个 float
  每 16 次迭代 1 次 cache miss → A 的 miss 率 6.25%

写 B[j*n+i]（j 递增，i 固定）：列写入！步长 = n × 4 = 4096 字节
  N=1024 时，步长 4096B >> 64B cache line
  每次写都是新的 cache line（且 B 全部 4MB 超过 L3 也无法重用）
  每次迭代都是 cache miss → miss 率 100%

汇总：
  读 A：(N×N)/16 = 65536 次 miss
  写 B：N×N = 1048576 次 miss（主要瓶颈）

  朴素转置 vs 分块转置的 DRAM 访问比 ≈ 16:1
```

### 4.2 朴素转置的访问模式可视化

```
矩阵 A（4×4 示例，N=4）：

内存布局（行优先）：
  A[0][0] A[0][1] A[0][2] A[0][3] | A[1][0] A[1][1] ...
  └──────── cache line 1 ─────────┘

朴素转置写入 B（i=0）：
  j=0: 写 B[0][0] → B 的 cache line 0   （新 CL，miss）
  j=1: 写 B[1][0] → B 的 cache line 64  （跳 1024 字节，miss）
  j=2: 写 B[2][0] → B 的 cache line 128 （跳 1024 字节，miss）
  j=3: 写 B[3][0] → B 的 cache line 192 （跳 1024 字节，miss）

4 次迭代：4 次写 miss（每次访问完全不同的 cache line）
最坏情况下，这些 cache line 甚至相互驱逐（冲突 miss）
```

### 4.3 分块转置的优化原理

```
分块转置（BLOCK=32，matrix.cpp 第 28-35 行）：

外层循环步长 BLOCK，每次处理 32×32 的 float 子块。

子块的内存开销：
  A 子块：32×32×4 = 4 KB
  B 子块：32×32×4 = 4 KB
  合计：8 KB < L1（32KB）→ 完全在 L1 内！

关键优化：
  在处理同一 B 子块的不同列时（j 在 [jj, jj+32) 范围内），
  B 的 cache line 已经被前几次访问带入 L1 cache，
  后续列写入直接命中 L1（时间局部性！），不再每次 miss。

子块内的 B 写入模式（仍是列序，但子块 32 列全在 L1）：
  j=jj:   写 B[jj..jj+31][ii]   → 32 次列写，但目标 CL 均在 L1
  j=jj+1: 写 B[jj..jj+31][ii+1] → L1 命中（上次循环已加载）
  ...
```

---

## 五、矩阵乘法：三重循环的性能深渊

### 5.1 循环顺序与 cache 性能

C 语言中三重循环有 6 种顺序（i,j,k 的排列），性能差异巨大：

```
C[i][j] += A[i][k] * B[k][j]

循环顺序    A 访问模式    B 访问模式    性能评级
i→j→k      行序（好）    列序（差）    中等（本代码朴素版）
i→k→j      行序（好）    行序（好）    最好  ← 最优循环顺序
k→i→j      列序（差）    行序（好）    中等
j→i→k      列序（差）    列序（差）    最差
j→k→i      列序（差）    行序（好）    差
k→j→i      列序（差）    列序（差）    最差
```

代码中朴素版本用 `i→j→k`，B 访问是列序；
分块版用 `ii→kk→jj→i→k→j`，最内层 `j` 循环保持 B 行序。

### 5.2 算术强度（Arithmetic Intensity）

```
算术强度 = 浮点运算量（FLOP）/ 内存访问量（bytes）

朴素矩阵乘法（N=256）：
  FLOP = 2 × N³ = 2 × 256³ ≈ 33.5 MFLOP（乘加各一）

  实际 DRAM 访问分析：
    每次计算 C[i][j]，内层 k 循环访问 B[k][j]（列序）
    B[k][j] 步长 N，几乎每次都缺失
    每次缺失加载 64B → N² 次 B 的列缺失 × 64B = 16 MB DRAM 传输

分块矩阵乘法（BLOCK=32）：
  FLOP：相同（33.5 MFLOP）

  实际 DRAM 访问：
    每个 BLOCK×BLOCK 子块仅从 DRAM 读一次（4KB）
    子块内部全部 L1 命中
    DRAM 传输量 = 3 × N² × 4B = 3 × 65536 × 4 ≈ 768 KB

  效率提升：16 MB / 768 KB ≈ 21倍更少的 DRAM 访问
```

---

## 六、分块优化（Blocking/Tiling）

### 6.1 分块原理

```mermaid
graph TD
    subgraph "朴素矩阵乘法：工作集超过 L1"
        W1["A[i][*]：256×4 = 1 KB，在 L1"]
        W2["B[*][j]：256×4 = 1 KB，步长 N，每次 DRAM"]
        W3["C[i][j]：4 字节（寄存器）"]
        W2 --> DRAM_B["每次 B 访问都是 DRAM miss！"]
    end

    subgraph "分块矩阵乘法：工作集在 L1 内"
        T1["A 子块：32×32×4 = 4 KB，L1 全命中"]
        T2["B 子块：32×32×4 = 4 KB，L1 全命中"]
        T3["C 子块：32×32×4 = 4 KB，L1 全命中"]
        T1 --> L1_ALL["3个子块共12 KB < L1(32 KB)"]
    end
```

### 6.2 分块大小的选择

```
原则：三个子块（A_tile, B_tile, C_tile）同时在 L1 内。

L1 Cache = 32 KB
三个子块占用 = 3 × BLOCK² × sizeof(float) ≤ L1 × 利用率
              BLOCK² ≤ 32768 × 0.8 / (3 × 4) = 2730
              BLOCK ≤ 52

实践选择 BLOCK = 32（2的幂次，方便硬件处理）：
  3 × 32² × 4 = 12 KB < 32 KB  ← 留有余量

更大 BLOCK = 64：
  3 × 64² × 4 = 48 KB > 32 KB  ← 溢出 L1，进入 L2（仍有收益）

代码中 BLOCK = MB = 32（matrix.cpp 第 49 行）
```

### 6.3 三重分块的循环结构详解

```cpp
// 分块矩阵乘法的循环嵌套（matrix.cpp 第 65-76 行）
void matmul_blocked(const float* A, const float* B, float* C, int n, int block) {
    memset((void*)C, 0, n * n * sizeof(float));

    for (int ii = 0; ii < n; ii += block)       // 外层：A/C 行分块
        for (int kk = 0; kk < n; kk += block)   // 外层：A列/B行分块（决定 A 子块复用）
            for (int jj = 0; jj < n; jj += block)   // 外层：B/C 列分块
                for (int i = ii; i < ii+block && i < n; i++)
                    for (int k = kk; k < kk+block && k < n; k++) {
                        float a = A[i*n+k];      // 将 A[i][k] 提升出 j 循环！
                        for (int j = jj; j < jj+block && j < n; j++)
                            C[i*n+j] += a * B[k*n+j];  // B 行序访问（步长 1）
                    }
}
```

**三个关键设计决策**：

1. **外层循环顺序 `ii→kk→jj`**：确保 `A[ii..ii+block][kk..kk+block]` 子块在整个 jj 循环中复用
2. **`float a = A[i*n+k]` 提升**：避免内层 j 循环重复加载同一元素，编译器通常放入寄存器
3. **最内层 j 循环**：`B[k*n+j]` 步长为 1，行序访问，硬件预取器可以完美处理

### 6.4 分块的工作集分析

```
在处理一个 (ii, kk, jj) 子块组合时，L1 中保持的数据：

A_tile = A[ii..ii+31][kk..kk+31] = 32×32×4 = 4 KB
B_tile = B[kk..kk+31][jj..jj+31] = 32×32×4 = 4 KB
C_tile = C[ii..ii+31][jj..jj+31] = 32×32×4 = 4 KB

合计 = 12 KB < 32 KB L1

对于整个 kk 循环（kk 从 0 到 n-step）：
  A_tile 每次重新加载（新 kk 行范围）
  B_tile 每次重新加载（新 kk 列范围）
  C_tile 在整个 kk 循环中保持（ii 和 jj 不变！）

→ C_tile 的重用次数 = n/block = 256/32 = 8 次  ← 关键：减少 C 的写回次数
→ A_tile 每次 kk 迭代加载一次，在 jj 循环中复用 n/block = 8 次
→ B_tile 每次 kk 和 jj 迭代加载一次，不可进一步复用（已最优）
```

---

## 七、代码深度解析

### 7.1 全局常量的含义

```cpp
static const int N = 1024;   // 转置矩阵大小：1024×1024 = 4 MB
static const int BLOCK = 32; // 转置分块大小

static const int M = 256;    // 乘法矩阵大小：256×256 = 256 KB（O(n³) 太慢不能用 1024）
static const int MB = 32;    // 乘法分块大小（与转置相同，共享 L1 大小约束）
```

转置用 N=1024（>L3 体现效果），乘法用较小 M=256（O(n³) 耗时约 n³/n² = n 倍于转置）。

### 7.2 bench_ms 模板

```cpp
template<typename F>
double bench_ms(F func, int reps = 3) {
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        auto t0 = Clock::now();
        func();
        auto t1 = Clock::now();
        best = std::min(best, ms(t1-t0).count());
    }
    return best;
}
```

**取最小值而非平均值**：
- 最小值 = 系统最优状态（cache 热、无 OS 中断、无竞争）
- 对于确定性算法（相同输入总是相同操作数），最小值最能体现 CPU 实际性能
- 平均值包含 OS 调度抖动（几十 ms 级别的噪声）

### 7.3 正确性验证

```cpp
void verify_transpose(const float* A, const float* B, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            assert(B[j * n + i] == A[i * n + j]);
}

// 矩阵乘法验证（允许浮点误差）
for (int i = 0; i < M*M; i++)
    assert(std::abs(MC1[i] - MC2[i]) < 0.01f);
```

转置用 `==` 精确比较（纯复制，无浮点运算），乘法用误差容限（累加有舍入误差）。

---

## 八、循环变换技术全集

### 8.1 循环交换（Loop Interchange）

```cpp
// 原始（内层 j 是列访问，差）：
for (int i = 0; i < n; i++)
    for (int j = 0; j < n; j++)
        sum += A[j][i];   // 列访问，步长 n，每次 cache miss

// 交换后（内层 i 是行访问，好）：
for (int j = 0; j < n; j++)
    for (int i = 0; i < n; i++)
        sum += A[j][i];   // 行访问，步长 1，cache 友好
```

**适用条件**：循环之间无依赖关系（可通过 Polyhedral 分析验证）。

### 8.2 循环分块（Loop Tiling / Blocking）

核心思想：将大循环分成两层（外层块循环 + 内层元素循环），使工作集适配 L1/L2。

```
转换方式：
  原始：for (i = 0; i < n; i += 1)
  分块：for (ii = 0; ii < n; ii += BLOCK)
            for (i = ii; i < min(ii+BLOCK, n); i += 1)
```

### 8.3 循环融合（Loop Fusion）

```cpp
// 原始（两次遍历，A 需要进 L1 两次）：
for (int i = 0; i < n; i++) B[i] = A[i] * 2;
for (int i = 0; i < n; i++) C[i] = A[i] + 1;

// 融合后（一次遍历，A 只进 L1 一次）：
for (int i = 0; i < n; i++) {
    float ai = A[i];      // 只加载一次
    B[i] = ai * 2;
    C[i] = ai + 1;
}
```

### 8.4 循环分裂（Loop Fission/Distribution）

与融合相反，当循环体过大导致工作集超 L1 时，分裂反而有益：

```cpp
// 原始（工作集 A+B+C+D = 4N 字节，可能超 L1）：
for (int i = 0; i < n; i++) {
    A[i] = f(A[i]);
    B[i] = g(B[i]);
    C[i] = h(C[i]);
    D[i] = k(D[i]);
}

// 分裂（每次只处理部分数组）：
for (int i = 0; i < n; i++) { A[i] = f(A[i]); B[i] = g(B[i]); }
for (int i = 0; i < n; i++) { C[i] = h(C[i]); D[i] = k(D[i]); }
```

### 8.5 各种循环变换的效果对比

| 变换技术 | 主要目标 | 适用场景 | 复杂度 |
|---------|---------|---------|-------|
| 循环交换 | 改善空间局部性 | 多维数组的列访问 | 低 |
| 循环分块 | 改善时间局部性 | 矩阵乘法、大工作集 | 中 |
| 循环融合 | 减少内存带宽 | 多次遍历同数组 | 低 |
| 循环分裂 | 减少 L1 压力 | 超大循环体 | 低 |
| 循环展开 | 减少分支，提升 ILP | 短循环体 | 中 |

---

## 九、流式访问 vs 随机访问：带宽对比

### 9.1 带宽利用率

```
理论内存带宽（DDR4-3200 双通道）= 51.2 GB/s

实际测量（Stream Benchmark）：
  顺序读写（memcpy）：~42 GB/s（理论的 82%）
  顺序求和：~38 GB/s（理论的 74%）
  → 硬件预取器完全填满内存流水线

随机访问（4KB 以上的数据集）：
  4-byte 随机读取：~120 MB/s（理论的 0.2%！）
  → 每次 cache miss 需要 65ns，带宽 = 8B / 65ns ≈ 120 MB/s

关键差距：流式 vs 随机 ≈ 300~400 倍
```

### 9.2 矩阵乘法的内存行为

```
朴素乘法（N=256）的内存访问量测量：

perf stat -e LLC-load-misses ./matrix_bench

典型结果：
  朴素：~8,000,000 LLC-load-misses × 64B = 512 MB DRAM 传输
  分块：~196,608  LLC-load-misses × 64B = 12.6 MB DRAM 传输

  减少了约 40 倍的 DRAM 访问，与理论分析（BLOCK=32 倍）吻合
```

---

## 十、编译与运行实验

### 10.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase02_locality -j$(nproc)
```

直接编译：

```bash
g++ -O2 -march=native -std=c++17 \
    phase02_locality/matrix.cpp \
    -o matrix_bench
```

### 10.2 运行与预期输出

```bash
./phase02_locality/matrix_bench  # 或 build 目录下的可执行文件
```

预期输出（Intel Core i7 @ 3.6 GHz，32 KB L1，256 KB L2）：

```
=== Matrix Transpose Benchmark (N=1024) ===
  Naive    transpose:    12.50 ms
  Blocked  transpose:     3.30 ms  (block=32)
  Speedup: 3.8x

=== Matrix Multiply Benchmark (N=256) ===
  Naive   matmul:   145.20 ms
  Blocked matmul:    23.50 ms  (block=32)
  Speedup: 6.2x

Key insight: blocked version keeps working set in L1/L2,
reducing DRAM accesses by ~block factor.
```

### 10.3 用 valgrind cachegrind 分析

```bash
# cachegrind 模拟 CPU 缓存（软件模拟，不依赖硬件）
g++ -O2 -g phase02_locality/matrix.cpp -o matrix_bench_dbg

valgrind --tool=cachegrind \
         --I1=32768,8,64 \
         --D1=32768,8,64 \
         --LL=8388608,16,64 \
         ./matrix_bench_dbg

# 查看带注释的输出
cg_annotate cachegrind.out.* --auto=yes

# 关键指标：
# D1  mr：L1 数据读 miss
# DLL mr：Last Level Cache 读 miss（= DRAM 访问）
# 朴素版 DLL mr 应该显著高于分块版
```

### 10.4 汇编分析

```bash
# 检查编译器是否向量化了内层循环
g++ -O2 -march=native -S -masm=intel matrix.cpp -o matrix.s
grep -E "ymm|vmulps|vaddps|vfmadd" matrix.s | head -20

# 预期：分块版内层 j 循环应有 AVX 向量化指令
# 若无，可尝试：-fopt-info-vec 查看向量化报告
g++ -O2 -march=native -fopt-info-vec matrix.cpp -o matrix_bench 2>&1 | grep "vectorized"
```

---

## 十一、进阶：自动调优分块大小

### 11.1 理论最优分块大小计算

```
设：
  L1_size = 32 KB
  float = 4 B
  三个子块：A_tile + B_tile + C_tile

约束：3 × BLOCK² × 4 ≤ L1_size × 利用率
      BLOCK ≤ √(32768 × 0.8 / 12) ≈ 46

实践：取 BLOCK = 32（最接近的 2 的幂，且留有余量）
```

### 11.2 多级分块（Two-level Tiling）

```cpp
// 对于 L1 + L2 协同优化：
// 外层块（L2 大小）：BLOCK_L2 = 128
// 内层块（L1 大小）：BLOCK_L1 = 32

for (int I = 0; I < n; I += BLOCK_L2)
    for (int K = 0; K < n; K += BLOCK_L2)
        for (int J = 0; J < n; J += BLOCK_L2)
            // L2 级：128×128 子块（192 KB）适配 L2（256 KB）
            for (int ii = I; ii < I+BLOCK_L2; ii += BLOCK_L1)
                for (int kk = K; kk < K+BLOCK_L2; kk += BLOCK_L1)
                    for (int jj = J; jj < J+BLOCK_L2; jj += BLOCK_L1)
                        // L1 级：32×32 子块（12 KB）适配 L1（32 KB）
                        for (int i = ii; ...)
                            for (int k = kk; ...)
                                for (int j = jj; ...)
                                    C[i*n+j] += A[i*n+k] * B[k*n+j];
```

---

## 十二、常见误区

### 12.1 误以为分块对小矩阵有收益

```cpp
// 对 N ≤ 64：整个矩阵（64*64*4*3 = 48 KB）已接近 L1
// 分块的额外循环控制开销可能抵消收益
// → 小矩阵用朴素版，大矩阵用分块版
if (n <= 64) matmul_naive(A, B, C, n);
else         matmul_blocked(A, B, C, n, 32);
```

### 12.2 忘记初始化 C

```cpp
// 错误：C 未清零，blocked 版中 C[i*n+j] += ... 会累加到脏数据
void matmul_blocked_buggy(const float* A, const float* B, float* C, int n, int block) {
    // 忘记 memset！会导致结果错误
    for (int ii = ...) ...
        C[i*n+j] += a * B[k*n+j];
}

// 正确：代码第 66 行 memset(C, 0, ...)
```

### 12.3 分块不能整除的边界问题

```cpp
// 错误：超出矩阵边界
for (int i = ii; i < ii+block; i++)    // 当 n 不是 block 整数倍时越界

// 正确（代码第 70-71 行）：
for (int i = ii; i < ii+block && i < n; i++)  // 边界保护
    for (int k = kk; k < kk+block && k < n; k++)
```

---

## 十三、总结

### 13.1 局部性优化的核心规则

```
规则 1：内层循环应遍历最后一维（行优先访问，步长为1）
规则 2：矩阵乘法首选 i→k→j 循环顺序（A 行序 + B 行序）
规则 3：分块大小：3×BLOCK²×元素大小 ≤ L1 × 0.8
规则 4：先用 perf/cachegrind 确认 cache miss 是瓶颈
规则 5：验证正确性后再比较性能
```

### 13.2 实测收益预期

| 优化 | 典型加速比 | 主要机制 |
|------|-----------|---------|
| 矩阵转置分块（N=1024） | 3~8× | 消除 B 的列写 cache miss |
| 矩阵乘法分块（N=256） | 4~10× | A/B/C 子块常驻 L1 |
| 列访问改行访问 | 5~20× | cache line 利用率从 6% → 100% |
| 循环融合（两次遍历合一） | 1.2~2× | 减少内存带宽 |

### 13.3 循环优化决策树

```mermaid
graph TD
    A["发现性能瓶颈"] --> B{perf: LLC-miss 高？}
    B -->|是| C{访问模式？}
    B -->|否| D["不是 cache 问题，找别的"]
    C -->|"列序访问"| E["循环交换"]
    C -->|"工作集超 L1"| F["循环分块"]
    C -->|"多次遍历同数组"| G["循环融合"]
    C -->|"不规则访问"| H["软件预取（Phase07）"]
    E --> I["验证正确性 + 重测"]
    F --> I
    G --> I
```

---

*上一章：[Phase 01 — 缓存层级与延迟测量](../phase01_cache_latency/README.md)*
*下一章：[Phase 03 — AoS vs SoA 数据布局优化](../phase03_aos_soa/README.md)*
