# Phase 03 — AoS vs SoA

## 一、两种数据布局

**AoS（Array of Structs）**：每个对象的所有字段连续存放。
**SoA（Struct of Arrays）**：同一字段的所有对象值连续存放。

```mermaid
graph TD
    subgraph AoS - Array of Structs
        direction LR
        P0["x0 y0 z0 vx0 vy0 vz0 | x1 y1 z1 vx1 vy1 vz1 | x2 y2 z2 ..."]
    end
    subgraph SoA - Struct of Arrays
        direction LR
        SX["x:  x0 x1 x2 x3 x4 ..."]
        SY["y:  y0 y1 y2 y3 y4 ..."]
        SZ["z:  z0 z1 z2 z3 z4 ..."]
        SVX["vx: vx0 vx1 vx2 ..."]
    end
```

---

## 二、Cache 利用率对比

场景：更新所有粒子的位置（只用 x/y/z 和 vx/vy/vz，不用 mass/charge 等其他字段）。

### AoS 的 Cache 浪费

```
AoS Particle（32 字节）:
┌──┬──┬──┬──┬──┬──┬──┬──┐
│x │y │z │vx│vy│vz│m │c │   每个粒子 8 个 float = 32 字节
└──┴──┴──┴──┴──┴──┴──┴──┘

一个 Cache Line（64 字节）装 2 个粒子：
[x0 y0 z0 vx0 vy0 vz0 m0 c0 | x1 y1 z1 vx1 vy1 vz1 m1 c1]

更新位置只用 x/y/z/vx/vy/vz，有效数据 6/8 = 75%
但加载了 m 和 c（无用），cache 利用率 75%
```

### SoA 的 Cache 利用率

```
SoA: xs[] ys[] zs[] vxs[] vys[] vzs[] ms[] cs[]

更新 xs[i] += vxs[i] * dt：
Cache line 加载 xs[0..15]（16个float，全部有用！）
再加载 vxs[0..15]（全部有用！）
Cache 利用率 100%
```

**结论**：当只访问部分字段时，SoA 的 cache 利用率是 AoS 的 **字段总数/使用字段数** 倍。

---

## 三、SIMD 友好性

SoA 布局对 SIMD 天然友好：

```cpp
// SoA + AVX2: 一次更新 8 个粒子的 x 坐标
__m256 vx8 = _mm256_loadu_ps(&vxs[i]);  // 8个vx
__m256 x8  = _mm256_loadu_ps(&xs[i]);   // 8个x
__m256 dt8 = _mm256_set1_ps(dt);
x8 = _mm256_fmadd_ps(vx8, dt8, x8);    // x += vx*dt (8个并行)
_mm256_storeu_ps(&xs[i], x8);
```

AoS 要做 deinterleave 才能向量化，复杂度高很多。

---

## 四、运行实验

```bash
./phase03_aos_soa/particles_bench
```

预期输出：
```
=== Particle System Benchmark (N=1,000,000) ===
AoS update_position:  12.3 ms
SoA update_position:   3.1 ms
Speedup: 3.97x

AoS struct size: 32 bytes (8 floats)
SoA uses only x/y/z/vx/vy/vz -> cache utilization 6/8 = 75% vs 100%
```
