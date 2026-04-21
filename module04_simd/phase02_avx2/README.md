# Phase 02 — AVX2：256位 SIMD 与 FMA

## 一、AVX2 简介：从 128 位到 256 位

AVX（Advanced Vector Extensions）在 Sandy Bridge（2011）引入，将寄存器宽度从 128 位扩展到 256 位。AVX2（Haswell，2013）在此基础上添加了**整数 SIMD**。

```
寄存器演进史：
MMX  (1997) : 64bit  = 8×int8  / 4×int16 / 2×int32
SSE  (1999) : 128bit = 4×float / 2×double
SSE2 (2001) : 128bit + 整数指令
AVX  (2011) : 256bit = 8×float / 4×double  (整数仍限128bit!)
AVX2 (2013) : 256bit + 整数SIMD + gather  ← 本节重点
AVX-512(2016): 512bit = 16×float
```

YMM 寄存器（256位）是 XMM 的高位扩展：

```
YMM0 (256 bit):
┌──────────────────────────────────────────────────────────────┐
│                    YMM0 (256 bit)                            │
├──────────────────────────┬───────────────────────────────────┤
│   XMM0 高128位            │      XMM0 低128位                 │
│   lane[7..4] (float)     │      lane[3..0] (float)          │
└──────────────────────────┴───────────────────────────────────┘

8×float32 布局：
┌────┬────┬────┬────┬────┬────┬────┬────┐
│ f7 │ f6 │ f5 │ f4 │ f3 │ f2 │ f1 │ f0 │
└────┴────┴────┴────┴────┴────┴────┴────┘
 高位←                              →低位（lane[0]）

4×double64 布局：
┌──────────┬──────────┬──────────┬──────────┐
│  d[3]    │  d[2]    │  d[1]    │  d[0]    │
└──────────┴──────────┴──────────┴──────────┘
```

---

## 二、AVX vs AVX2 的核心区别

| 特性 | AVX（Sandy Bridge）| AVX2（Haswell）|
|------|-------------------|---------------|
| 浮点SIMD宽度 | 256bit（8×float）| 256bit（8×float）|
| **整数SIMD** | **128bit only** | **256bit** |
| FMA指令 | 无 | **有（vfmadd231ps等）** |
| gather指令 | 无 | **有（vgatherdps等）** |
| 广播指令 | 有限 | 更完整（vbroadcastss/sd）|
| 移位指令 | 128bit only | 256bit |

**关键点**：如果你用 `-mavx` 编译，`_mm256_add_epi32`（整数）不会编译通过，必须用 `-mavx2`。

```
AVX 下整数操作的坑：
_mm256_add_ps   ← OK (浮点 AVX 支持)
_mm256_add_epi32 ← 需要 AVX2！
```

---

## 三、FMA（Fused Multiply-Add）

### 什么是 FMA

FMA 将乘法和加法融合为一条指令：

```
普通方式（2条指令）：
  mulps xmm0, xmm1    ; xmm0 = xmm0 * xmm1
  addps xmm0, xmm2    ; xmm0 = xmm0 + xmm2

FMA（1条指令）：
  vfmadd213ps ymm0, ymm1, ymm2  ; ymm0 = ymm1*ymm0 + ymm2
```

### FMA 的双重优势

**性能优势**：
- 1 条指令完成 2 次浮点运算 → 理论峰值 FLOPS 翻倍
- Skylake 的 FMA 吞吐：0.5 cycles/instruction（每周期 2 条！）
- 每周期最多 16 次 float FMA = **32 GFLOPS（@2GHz）**

**精度优势**（IEEE 754-2008 规定）：
```
普通: result = round(round(a*b) + c)   ← 两次舍入误差
FMA:  result = round(a*b + c)          ← 只有一次舍入
```

示例：`a=1e20, b=1e-20, c=-1.0`
```
普通: round(a*b)=1.0, 1.0+(-1.0)=0.0  → 丢失精度
FMA:  a*b-1.0 的精确值是接近0的小数    → 更精确
```

### FMA 的三种变体

```cpp
// 命名规则：vfmadd<213/132/231>ps
// 数字表示操作数顺序：1=dst/acc, 2=src1, 3=src2
//   213: dst = src2*dst + src1  → a*c + b（其中dst=a, src1=b, src2=c）
//   132: dst = dst*src2 + src1  → a*c + b
//   231: dst = src1*src2 + dst  → b*c + a

// 最常用（SAXPY: y = a*x + y）：
__m256 vy = _mm256_fmadd_ps(va, vx, vy);  // vy = va*vx + vy
// 对应 vfmadd213ps ymm_vy, ymm_va, ymm_vx

// 代码（test.cpp L16）：
vy = _mm256_fmadd_ps(va, vx, vy);   // vy = va*vx + vy (fused!)
```

---

## 四、SAXPY：AVX2+FMA 实战

SAXPY = "**S**calar **A** times **X** **P**lus **Y**"，BLAS Level-1 基准操作：

```
y[i] = a * x[i] + y[i]    for all i
```

### 标量 vs AVX2 对比

```
标量版（每次循环1个元素）：
  for i in [0,n):
    y[i] = a*x[i] + y[i]   ← 1次乘法 + 1次加法 + 2次内存操作

AVX2+FMA（每次循环8个元素）：
  for i in [0,n,8):
    vy[i:i+8] = va * vx[i:i+8] + vy[i:i+8]   ← 8路并行FMA
```

### 代码解析（test.cpp）

```cpp
void saxpy_avx2(float a, const float* x, float* y, int n) {
    __m256 va = _mm256_set1_ps(a);        // a广播到8个lane
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vx = _mm256_loadu_ps(x + i);  // 加载8个x
        __m256 vy = _mm256_loadu_ps(y + i);  // 加载8个y
        vy = _mm256_fmadd_ps(va, vx, vy);    // vy = va*vx + vy（FMA！）
        _mm256_storeu_ps(y + i, vy);         // 存储8个结果
    }
    for (; i < n; i++) y[i] = a * x[i] + y[i];  // 尾部
}
```

### 性能模型（N=4M，Skylake）

```
数据量：4M float × 2数组（x,y）= 32MB
内存带宽：~40 GB/s（典型DDR4双通道）
理论时间：32MB / 40GB/s = 0.8ms

AVX2 计算量：4M × 1 FMA = 8M FLOP
理论计算时间：8M FLOP / (32 GFLOP/s) = 0.25ms

→ SAXPY 是内存带宽受限（Memory Bound）操作
  实际加速比取决于内存带宽，而不是FLOP数
```

基准测试结果示例：
```
saxpy N=4194304: scalar=18.5ms, avx2=5.2ms, speedup=3.6x
```

（并非理论8x，因为受限于内存带宽而非计算能力）

---

## 五、vzeroupper：避免 AVX-SSE 转换惩罚

### 问题背景

AVX 的 YMM 寄存器是 XMM 寄存器的上层扩展（high 128bits）。当混用 AVX 代码和旧版 SSE 代码（库函数）时，如果 YMM 的高位处于"dirty"状态，CPU 在切换到 SSE 指令时需要**保存/恢复高位**，引发最多 100 个周期的惩罚。

```
AVX 寄存器状态机：
  ┌─────────────────────────────────────┐
  │ Clean 状态: YMM高128位 = 0          │
  │ Dirty 状态: YMM高128位 有内容       │
  └─────────────────────────────────────┘

状态转换：
  执行任何 VEX 编码的 256bit 操作 → 变 Dirty
  执行 vzeroupper/vzeroall → 变 Clean
  执行旧版 SSE 指令时如果是 Dirty → 惩罚！
```

### vzeroupper 的用法

```cpp
// 在调用可能使用 SSE 的代码之前
asm volatile ("vzeroupper");

// 或在 AVX 函数末尾（推荐）：
float dot_avx2_asm(...) {
    // ... AVX 计算 ...
    asm volatile (
        "vzeroupper\n"        // ← 清除 YMM 高位（见 dot_product.cpp L58）
        : [result] "=m"(result)
        // ...
    );
}
```

**编译器自动处理**：用 `_mm256_*` intrinsic 编写的代码，GCC/Clang 会自动在函数返回前插入 `vzeroupper`（当函数可能被 SSE 代码调用时）。但内联汇编需要手动添加。

### 实际测试惩罚

```bash
# 构造一个有/无 vzeroupper 对比的场景：
# 在 AVX 函数后立刻调用 printf（使用SSE的C库函数）
# 有 vzeroupper: ~0 额外周期
# 无 vzeroupper: ~60-100 额外周期（Sandy Bridge/Haswell）
```

---

## 六、256 位 Load/Store 的对齐要求

```cpp
// 32字节对齐加载（要求地址是32的倍数）
alignas(32) float arr[8];
__m256 v = _mm256_load_ps(arr);    // movaps 指令

// 非对齐加载
float arr2[8];
__m256 v2 = _mm256_loadu_ps(arr2); // vmovups 指令
```

**AVX2 的跨缓存行惩罚**比 SSE2 更显著，因为 256 位数据跨越缓存行边界（64字节）的概率更高。热点循环中建议使用 `alignas(32)` 或 `posix_memalign(32)`。

---

## 七、Gather/Scatter 指令（AVX2 新增）

Gather 允许从**非连续内存**地址收集数据：

```cpp
// 普通 load：从连续地址加载（步长=1）
__m256 v = _mm256_loadu_ps(base);          // base[0..7]

// gather：从不连续地址加载（步长任意）
__m256i indices = _mm256_set_epi32(14,12,10,8,6,4,2,0);  // 步长=2
__m256 v = _mm256_i32gather_ps(base, indices, 4);         // base[0,2,4,6,8,10,12,14]
// 第三个参数 scale: 1/2/4/8（字节缩放）
```

**性能警告**：Gather 指令在 Haswell 上较慢（~10 cycles），在 Skylake+ 上有所改善，但仍比连续 load 慢。只有在确实无法重排数据布局时才使用。

```mermaid
graph TD
    A["连续内存访问<br>base[0..7]"] -->|"_mm256_loadu_ps"| B["1条vmovups<br>~4 cycles"]
    C["非连续访问<br>base[0,2,4,6,8,10,12,14]"] -->|"_mm256_i32gather_ps"| D["1条gather<br>~10-20 cycles"]
    E["非连续访问（无AVX2）"] -->|"8次标量load"| F["8条mov<br>~8+ cycles"]
```

---

## 八、AVX2 数据类型速查

```
_mm256_<op>_<type>

type 后缀：
  ps   = packed single (8×float32)
  pd   = packed double (4×double64)
  epi8  = packed signed int8   (32个)
  epi16 = packed signed int16  (16个)
  epi32 = packed signed int32  (8个)   ← 需要 AVX2
  epi64 = packed signed int64  (4个)   ← 需要 AVX2
  epu8/16/32 = unsigned 版本           ← 需要 AVX2
```

### 常用 AVX2 Intrinsic

| Intrinsic | 作用 | 周期(Skylake) |
|-----------|------|-------------|
| `_mm256_set1_ps(x)` | 广播float到8个lane | 1 |
| `_mm256_loadu_ps(p)` | 非对齐加载8 float | 4 |
| `_mm256_storeu_ps(p,v)` | 非对齐存储8 float | 4 |
| `_mm256_add_ps(a,b)` | 8路加法 | 4 |
| `_mm256_fmadd_ps(a,b,c)` | a*b+c（FMA） | 4 |
| `_mm256_setzero_ps()` | 清零 | 0（消除） |
| `_mm256_castps256_ps128(v)` | 提取低128位 | 0（无指令）|
| `_mm256_extractf128_ps(v,1)` | 提取高128位 | 1 |

---

## 九、水平求和（8 floats → 1 float）

AVX2 点积（dot_product.cpp L26-31）中的水平规约：

```cpp
// 1. 将 256bit 分为两个 128bit，相加
__m128 lo  = _mm256_castps256_ps128(sum);    // 低128: [s0,s1,s2,s3]
__m128 hi  = _mm256_extractf128_ps(sum, 1); // 高128: [s4,s5,s6,s7]
__m128 s4  = _mm_add_ps(lo, hi);            // [s0+s4, s1+s5, s2+s6, s3+s7]

// 2. SSE 水平加法
__m128 s2  = _mm_hadd_ps(s4, s4);  // [s0+s4+s1+s5, s2+s6+s3+s7, ...]
__m128 s1  = _mm_hadd_ps(s2, s2);  // [total, ...]
float result; _mm_store_ss(&result, s1);

// 步骤图示：
// sum:  [s0, s1, s2, s3, s4, s5, s6, s7]
//        ↓   ↓   ↓   ↓   ↓   ↓   ↓   ↓
// lo:  [s0, s1, s2, s3]   hi: [s4, s5, s6, s7]
//   s4 = lo+hi: [s0+s4, s1+s5, s2+s6, s3+s7]
//   s2 = hadd:  [s0+s4+s1+s5, s2+s6+s3+s7, ...]
//   s1 = hadd:  [total, ...]
```

---

## 十、编译选项

```bash
# 启用 AVX2 + FMA
g++ -O3 -mavx2 -mfma test.cpp -o test

# 启用所有本机支持指令集（最优化，但不可移植）
g++ -O3 -march=native test.cpp -o test

# 检查 CPU 支持
grep -m1 'flags' /proc/cpuinfo | grep -o 'avx2'
grep -m1 'flags' /proc/cpuinfo | grep -o 'fma'

# 编译期检查（代码中）：
#ifdef __AVX2__
    // AVX2 代码
#endif
#ifdef __FMA__
    // FMA 代码
#endif
```

---

## 十一、常见陷阱

| 陷阱 | 说明 | 解决方案 |
|------|------|---------|
| AVX指令无整数 | `_mm256_add_epi32` 需要AVX2 | 确认用 `-mavx2` |
| 忘记 vzeroupper | 调用SSE库函数后性能下降 | 函数末尾加 `vzeroupper` |
| FMA不可用 | 编译报错undefined `_mm256_fmadd_ps` | 加 `-mfma` 编译选项 |
| 128bit提取误用 | `castps256_ps128` vs `extractf128` | cast是零开销，extract需1指令 |
| 基准测试不准 | 未做 warmup 或迭代次数不够 | 至少10次迭代取平均 |

---

## 十二、运行实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase02_avx2/phase02_avx2_test

# 期望输出（4M元素）：
# saxpy N=4194304: scalar=18.5ms, avx2=5.2ms, speedup=3.6x

# 查看生成的 FMA 指令：
objdump -d -M intel ./phase02_avx2/phase02_avx2_test | grep vfmadd

# 检查 vzeroupper 是否正确插入：
objdump -d -M intel ./phase02_avx2/phase02_avx2_test | grep vzeroupper
```
