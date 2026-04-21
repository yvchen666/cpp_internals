# Phase 05 — 矩阵乘法优化

## 一、矩阵乘法的计算特征

矩阵乘法 C = A × B，其中 A、B、C 均为 N×N 的 float 矩阵：

- **计算量**：2N³ FLOP（N³次乘法 + N³次加法）
- **内存访问**：3N² floats 读写（最佳情况，全在缓存时）
- **算术强度（Arithmetic Intensity）**：2N³ FLOP / (3N² × 4 bytes) = N/6 FLOP/byte

```
N=256:  AI = 256/6 ≈ 43 FLOP/byte
N=1024: AI = 1024/6 ≈ 171 FLOP/byte
N=4096: AI = 4096/6 ≈ 683 FLOP/byte
```

---

## 二、Roofline 模型

Roofline 模型用于判断一个计算是**计算受限**还**内存带宽受限**：

```
性能（GFLOP/s）
     │
峰值 │ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─ ─  计算峰值（如 256 GFLOP/s）
FLOP │                    ╱
     │                   ╱  计算受限区域
     │                  ╱
     │                 ╱
     │         ───────╱────────── 内存带宽受限区域
     │        ╱
     │       ╱  内存带宽限制线
     │      ╱   斜率 = 内存带宽（如 40 GB/s）
     │─────╱───────────────────────────────────
     0         拐点AI        算术强度（FLOP/byte）

典型 CPU（Skylake i7-8700）：
  计算峰值（AVX2 FP32）: 8 float × 8 lanes × 2 FMA ports × 3.6GHz ≈ 460 GFLOP/s
  内存带宽（DDR4-2666）: ~40 GB/s
  拐点 AI: 460/40 ≈ 11.5 FLOP/byte

矩阵乘法在 N>=100 时 AI >> 11.5，属于计算受限
→ 优化目标：提升 FLOP/s（用 AVX2+FMA），而非减少内存访问
```

---

## 三、朴素实现的性能问题

### 代码（bench.cpp L16-24）

```cpp
void matmul_naive(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            float s = 0;
            for (int k = 0; k < n; k++)
                s += A[i*n+k] * B[k*n+j];   // B 的访问是列优先！
            C[i*n+j] = s;
        }
}
```

### 缓存行为分析

```
A 的访问：A[i][0], A[i][1], ..., A[i][n-1]  → 行优先，连续 ✓
B 的访问：B[0][j], B[1][j], ..., B[n-1][j]  → 列优先，跨步！✗

B 的内存布局（行主序）：
  B[0][0] B[0][1] B[0][2] ... B[0][n-1]
  B[1][0] B[1][1] B[1][2] ... B[1][n-1]
  ...

访问 B[k][j]（固定 j，变化 k）= 每次跳跃 n*4 = 1024 字节（N=256）
→ 每次访问都是缓存 miss！

N=256 时 B 矩阵大小 = 256*256*4 = 256KB
→ 超出 L1（32KB）但在 L2（256KB）范围内
→ 大量 L1 miss，性能很差
```

### 缓存 Miss 的量化

```
朴素版：B 的访问完全不利于缓存
  总缓存 miss ≈ N³/（缓存行容量）
  N=256: 256³ / (64/4) = 16,777,216 / 16 ≈ 1M 次 L1 miss

分块版：每个块适合 L1 缓存
  每块 32×32×4B = 4KB → 适合 L1
  总 L1 miss ≈ 3N²/(缓存行容量) × (N/BLOCK)
  ≈ 显著减少
```

---

## 四、缓存分块（Cache Blocking/Tiling）

### 原理

将矩阵划分为小块，使每个块能完全放入 L1/L2 缓存：

```
Block size 选择准则：
  3 × BLOCK² × sizeof(float) < L1_cache_size
  3 × BLOCK² × 4 < 32KB
  BLOCK² < 2730
  BLOCK < 52

实践中通常取 16、32 或 64，这里用 BLOCK=32
```

### 分块矩阵乘法（bench.cpp L27-39）

```cpp
static const int BLOCK = 32;
void matmul_blocked(const float* A, const float* B, float* C, int n) {
    // 初始化 C 为 0
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) C[i*n+j] = 0;

    for (int ii = 0; ii < n; ii += BLOCK)
      for (int kk = 0; kk < n; kk += BLOCK)    // ← kk 在 jj 外侧！
        for (int jj = 0; jj < n; jj += BLOCK)
          for (int i = ii; i < ii+BLOCK && i < n; i++)
            for (int k = kk; k < kk+BLOCK && k < n; k++) {
              float a = A[i*n+k];               // 只加载一次
              for (int j = jj; j < jj+BLOCK && j < n; j++)
                C[i*n+j] += a * B[k*n+j];      // B 的访问变为行优先
            }
}
```

### 循环顺序的重要性

```
注意：循环顺序是 ii-kk-jj，不是 ii-jj-kk

原因：
  ii-jj-kk 顺序：需要反复重新加载 A 和 B 块
  ii-kk-jj 顺序：A[ii:ii+BLOCK][kk:kk+BLOCK] 保持在寄存器/缓存中
                  当遍历所有 jj 块时

访问模式（ii-kk-jj）：
  固定 ii, kk → 遍历 jj → 对所有 j，B[kk:kk+BLOCK][jj:jj+BLOCK] 连续访问
```

---

## 五、AVX2 矩阵乘法

### 实现（bench.cpp L43-60）

```cpp
void matmul_avx2(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < n; k++) {
            __m256 a_bcast = _mm256_set1_ps(A[i*n+k]); // 广播 A[i][k]
            int j = 0;
            for (; j + 8 <= n; j += 8) {
                __m256 b = _mm256_loadu_ps(&B[k*n+j]);  // 连续加载 B 的一行
                __m256 c = _mm256_loadu_ps(&C[i*n+j]);  // 加载 C 的一行
                c = _mm256_fmadd_ps(a_bcast, b, c);     // c += A[i][k] * B[k][j..j+7]
                _mm256_storeu_ps(&C[i*n+j], c);
            }
            for (; j < n; j++) C[i*n+j] += A[i*n+k] * B[k*n+j];
        }
    }
}
```

### AVX2 版的访问模式分析

```
循环变量: i（行）, k（内积维度）, j（SIMD化的列）

A[i][k] = 标量，广播到 8 个 lane
B[k][j..j+7] = 连续8个float，单次 vmovups
C[i][j..j+7] = 连续8个float，读-改-写

对于固定的 (i, k)：
  - A[i][k] 只加载一次 → _mm256_set1_ps
  - B[k][0..n-1] 连续扫描 → 缓存友好
  - C[i][0..n-1] 连续扫描 → 缓存友好

FMA 利用率：每个内层循环 1 次 FMA = 16 FLOP/cycle（8路×2）
```

---

## 六、性能阶梯

N=256 的典型基准结果：

```
=== MatMul Benchmark (N=256) ===
Naive:   XXX ms    ← 大量 cache miss，差
Blocked: XXX ms    ← cache 友好，快 2-5x
AVX2:    XXX ms    ← 8路FMA，快 10-20x（相对朴素版）
```

### 性能计算

```
N=256 的计算量：2 × 256³ = 33,554,432 FLOP ≈ 33 MFLOP

如果 AVX2 版跑 5ms：
  实际性能 = 33 MFLOP / 0.005s = 6.7 GFLOP/s

理论峰值（单核 AVX2 FMA，3GHz）：
  = 8 float/FMA × 2 FMA-ports × 3GHz = 48 GFLOP/s

利用率 = 6.7 / 48 ≈ 14%

→ 还有很大优化空间（需要结合分块 + 多累加器 + 预取）
```

---

## 七、进一步优化思路（超出本节）

### 1. 分块 + AVX2 结合（GEBP 算法）

高性能 BLAS（OpenBLAS/MKL）使用 GEBP（General matrix-matrix product by panels）：

```
通用框架：
  - L1 分块：适配 L1 缓存（约 4KB，16×16 float）
  - L2 分块：适配 L2 缓存（256KB，64×64 float）
  - L3 分块：适配 L3 缓存（6MB，256×256 float）
  - 每个最内层使用 AVX2 微内核（通常 8×24 或 6×16 float tile）
```

### 2. B 矩阵转置预处理

```cpp
// 将 B 转置后存储，使 B[j][k] 连续访问变为行优先
// 代价：O(N²) 转置预处理
// 收益：朴素版变为全行优先访问，性能提升 2-4x
```

### 3. 多累加器消除 FMA 延迟

```cpp
// 展开 4×8 tile：4个C的列 × 8个SIMD lane
// 需要 4 个 YMM 累加器（避免 4 周期 FMA 延迟瓶颈）
```

---

## 八、运行实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase05_matmul/phase05_matmul_test

# 期望输出（N=256）：
# === MatMul Benchmark (N=256) ===
# Naive:   XXX ms
# Blocked: XXX ms  (Xx)
# AVX2:    XXX ms  (Xx)   ← 需要 -mavx2 编译

# 验证正确性：
./phase05_matmul/phase05_matmul_test --gtest_filter=MatMul.Correctness

# 查看 AVX2 内层循环汇编：
objdump -d -M intel ./phase05_matmul/phase05_matmul_test \
    | grep -A 30 "matmul_avx2" | grep -E "vfmadd|vmovups|vbroadcast"
```

---

## 九、关键总结

| 优化手段 | 解决的问题 | 预期加速 |
|---------|---------|---------|
| 朴素版 | 基准 | 1x |
| 缓存分块 | B矩阵列访问的cache miss | 2-5x |
| AVX2 内层循环 | 计算吞吐（FLOP/cycle）| 5-10x（相对块版）|
| 分块+AVX2结合 | 两者叠加 | 15-30x（相对朴素）|
| 多累加器展开 | FMA延迟隐藏 | 额外 2-4x |
| OpenBLAS/MKL | 工程级实现 | 达理论峰值的 70-90% |

**核心原则**：矩阵乘法是计算受限的，但只有在数据都在缓存中时才能充分利用计算能力。因此**缓存分块是先决条件，AVX2是性能放大器**。
