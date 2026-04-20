# Phase 02 — 空间局部性 vs 时间局部性

## 一、两种局部性原理

**空间局部性（Spatial Locality）**：访问一个地址后，近期可能访问附近的地址。
**时间局部性（Temporal Locality）**：近期访问过的地址，近期可能再次访问。

CPU 缓存的设计完全依赖这两条原理。违反它们就会导致 cache miss 飙升。

---

## 二、矩阵转置的 Cache 分析

### 朴素转置（行列访问）

```
源矩阵 A[N][N]（行优先存储）
┌──────────────────────────────────┐
│ A[0][0] A[0][1] A[0][2] A[0][3] │  ← 连续内存，一个 cache line
│ A[1][0] A[1][1] A[1][2] A[1][3] │
│ A[2][0] A[2][1] A[2][2] A[2][3] │
│ A[3][0] A[3][1] A[3][2] A[3][3] │
└──────────────────────────────────┘

转置：B[j][i] = A[i][j]

读 A[0][0], A[1][0], A[2][0] ... ← 列访问，每次跨 N*4 字节！
每次访问一个新的 cache line → N 个 cache miss per column
```

对于 1024×1024 矩阵，朴素转置每次列访问都会触发 cache miss，造成 **~100 万次** L3/DRAM miss。

### 分块转置（Cache Blocking）

```mermaid
graph TD
    subgraph 朴素转置
        A1["读 A[0][0]"] --> A2["读 A[1][0]"] --> A3["读 A[2][0]"]
        A3 --> A4["每次都是新 cache line"]
    end

    subgraph 分块转置 Block=32
        B1["读 A[0..31][0..31]\n这个小块全部在 L1 内"] --> B2["写 B[0..31][0..31]"]
        B2 --> B3["移到下一个 32×32 块"]
    end
```

**分块大小选择**：选择 B 使得 2×B×B×sizeof(float) ≤ L1 Cache 大小。
例如 L1=32KB，float=4B，则 B=√(32KB/8B)=64，取 B=32 更保守。

---

## 三、分块矩阵乘法

朴素矩阵乘法 `C[i][j] += A[i][k] * B[k][j]` 的 cache 问题：
- `A` 行访问：cache 友好 ✓
- `B` 列访问：每次都是新 cache line ✗（最严重的问题）

```mermaid
graph LR
    subgraph 内存中
        MA["A 按行存储\nA[0][0],A[0][1],..."]
        MB["B 按行存储\nB[0][0],B[0][1],..."]
    end

    subgraph 访问模式
        PA["A[i][k]: 行扫描\nstride=1, prefetch OK"]
        PB["B[k][j]: 列扫描\nstride=N, 每次 cache miss!"]
    end
```

分块后，每个 B 的子块在计算过程中保持在 L1/L2 中，重用次数从 1 次提升到 B 次。

---

## 四、valgrind cachegrind 使用方法

```bash
# 编译（带调试信息）
g++ -O2 -g matrix.cpp -o matrix

# 用 cachegrind 模拟缓存
valgrind --tool=cachegrind --cache-sim=yes ./matrix

# 查看详细输出
cg_annotate cachegrind.out.<pid>

# 关键指标：
# I refs      : 指令 cache 引用
# D refs      : 数据 cache 引用
# D1 misses   : L1 数据 cache miss
# LLd misses  : Last Level Cache data miss

# 比较朴素 vs 分块的 LLd miss 数量——分块版应该少 10x 以上
```

---

## 五、运行实验

```bash
./phase02_locality/matrix_bench
```

预期输出：
```
=== Matrix Transpose Benchmark (N=1024) ===
Naive transpose:   450.2 ms  (cache miss rate: ~25%)
Blocked transpose:  45.3 ms  (cache miss rate: ~2%)
Speedup: 9.9x

=== Matrix Multiply Benchmark (N=256) ===
Naive matmul:     2340 ms
Blocked matmul:    185 ms
Speedup: 12.6x
```
