# Phase 01 — SSE2 基础 Intrinsic

## 一、SIMD 的本质：为什么需要它

现代 CPU 的瓶颈往往不是计算速度，而是**指令发射带宽和内存带宽**。标量代码每条算术指令只处理一个数据，大量时钟周期被浪费。SIMD（Single Instruction Multiple Data）通过宽寄存器让一条指令同时处理多个数据，从根本上提升吞吐量。

```
标量模式（4次加法 = 4条指令）：
  addss xmm0, xmm1    ; float[0] 相加
  addss xmm0, xmm1    ; float[1] 相加
  addss xmm0, xmm1    ; float[2] 相加
  addss xmm0, xmm1    ; float[3] 相加

SIMD 模式（4次加法 = 1条指令）：
  addps xmm0, xmm1    ; [f0,f1,f2,f3] 同时相加 ← 4倍吞吐
```

```mermaid
graph LR
    subgraph 标量执行
        S1["Cycle 1: a0+b0"] --> S2["Cycle 2: a1+b1"] --> S3["Cycle 3: a2+b2"] --> S4["Cycle 4: a3+b3"]
    end
    subgraph SSE2并行执行
        V1["Cycle 1: [a0+b0, a1+b1, a2+b2, a3+b3]"]
    end
```

---

## 二、XMM 寄存器布局（128 位）

x86-64 有 16 个 XMM 寄存器（XMM0–XMM15），每个 **128 bit = 16 字节**：

```
XMM0 (128 bit = 16 bytes):

作为 4×float32（最常用）：
┌──────────────┬──────────────┬──────────────┬──────────────┐
│  lane[3]     │  lane[2]     │  lane[1]     │  lane[0]     │
│  float 32b   │  float 32b   │  float 32b   │  float 32b   │
│  bit[127:96] │  bit[95:64]  │  bit[63:32]  │  bit[31:0]   │
└──────────────┴──────────────┴──────────────┴──────────────┘

作为 2×double64：
┌─────────────────────────────┬─────────────────────────────┐
│       double[1]             │       double[0]             │
│       bit[127:64]           │       bit[63:0]             │
└─────────────────────────────┴─────────────────────────────┘

作为 8×int16：
┌────┬────┬────┬────┬────┬────┬────┬────┐
│ i7 │ i6 │ i5 │ i4 │ i3 │ i2 │ i1 │ i0 │  每个 16bit
└────┴────┴────┴────┴────┴────┴────┴────┘

作为 16×int8：
┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
│15│14│13│12│11│10│ 9│ 8│ 7│ 6│ 5│ 4│ 3│ 2│ 1│ 0│  每个 8bit
└──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┘
```

**关键规则**：`_mm_set_ps(d, c, b, a)` 是**从高到低**赋值，即 lane[3]=d, lane[2]=c, lane[1]=b, lane[0]=a。

---

## 三、SSE2 Intrinsic 命名规则

```
_mm_<op>_<type>
 │    │     │
 │    │     └── 数据类型
 │    │           ps  = packed single (4×float32)
 │    │           pd  = packed double (2×double64)
 │    │           epi8/16/32/64 = packed signed int 8/16/32/64
 │    │           epu8/16/32    = packed unsigned int
 │    │           ss  = scalar single (只操作 lane[0])
 │    │           sd  = scalar double
 │    │
 │    └────── 操作
 │              load/store/loadu/storeu
 │              add/sub/mul/div/sqrt
 │              cmp (cmpeq/cmpgt/cmplt/...)
 │              set/set1/setzero
 │              hadd/hsub (水平操作)
 │              shuffle/unpacklo/unpackhi
 │              movemask
 │
 └──────── 寄存器宽度前缀
              _mm     = 128bit (SSE/SSE2)
              _mm256  = 256bit (AVX/AVX2)
              _mm512  = 512bit (AVX-512)
```

### 常用 SSE2 Intrinsic 速查表

| Intrinsic | 对应指令 | 作用 | 注意事项 |
|-----------|---------|------|---------|
| `_mm_set1_ps(x)` | `movss`+`shufps` | 广播标量到4个lane | 编译期展开 |
| `_mm_setzero_ps()` | `xorps xmm0,xmm0` | 清零寄存器 | 最快清零方式 |
| `_mm_load_ps(p)` | `movaps` | 对齐加载4 float | **p必须16字节对齐** |
| `_mm_loadu_ps(p)` | `movups` | 非对齐加载4 float | 现代CPU上差距极小 |
| `_mm_store_ps(p,v)` | `movaps` | 对齐存储 | p必须16字节对齐 |
| `_mm_storeu_ps(p,v)` | `movups` | 非对齐存储 | 推荐用于通用场景 |
| `_mm_add_ps(a,b)` | `addps` | 4路float加法 | latency=4, throughput=0.5 |
| `_mm_mul_ps(a,b)` | `mulps` | 4路float乘法 | latency=4, throughput=0.5 |
| `_mm_hadd_ps(a,b)` | `haddps` | 水平相加 | throughput=3（较慢！） |
| `_mm_cmpgt_ps(a,b)` | `cmpps` | 逐元素比较>，返回mask | 结果是全0或全1的float |
| `_mm_movemask_ps(v)` | `movmskps` | 提取每个lane的符号位 | 返回4bit整数 |
| `_mm_store_ss(p,v)` | `movss` | 存储lane[0]到内存 | 用于提取标量结果 |

---

## 四、内存对齐深度解析

### 为什么需要对齐

SIMD 加载指令本质上是从内存读取连续的 16/32 字节。如果地址跨越**缓存行边界**（64字节），会引发两次内存访问：

```
缓存行边界（每64字节）：
  0x00  0x10  0x20  0x30  0x40  ...

对齐访问（_mm_load_ps 到 0x10 起始）：
  ├──────16B──────┤
  0x10                          ← 单次缓存行访问 ✓

非对齐访问（_mm_loadu_ps 到 0x38 起始）：
              ├──────16B──────┤
              0x38  │  0x40    ← 跨越缓存行！可能两次访问
```

### 对齐分配方法

```cpp
// 方法1：alignas（C++11）
alignas(16) float arr[16];         // 栈上16字节对齐
alignas(32) float avx_arr[32];     // AVX需要32字节对齐

// 方法2：posix_memalign
float* p;
posix_memalign((void**)&p, 16, n * sizeof(float));

// 方法3：aligned_alloc（C11/C++17）
float* p = (float*)aligned_alloc(16, n * sizeof(float));

// 方法4：_mm_malloc（Intel intrinsic）
float* p = (float*)_mm_malloc(n * sizeof(float), 16);
_mm_free(p);  // 必须用 _mm_free 释放
```

### 现代 CPU 上的实际差距

| CPU代 | 对齐 vs 非对齐 | 跨缓存行惩罚 |
|-------|--------------|------------|
| Nehalem (2008) | 约1周期差 | ~5-10周期 |
| Sandy Bridge+ | 几乎无差 | ~4周期 |
| Skylake+ | 无差 | ~2周期 |

**结论**：`_mm_loadu_ps` 在现代CPU上足够用，除非确认是热点且有跨行访问。

---

## 五、垂直操作 vs 水平操作

### 垂直操作（快）

各lane独立计算，天然并行：

```
addps: [a0,a1,a2,a3] + [b0,b1,b2,b3] = [a0+b0, a1+b1, a2+b2, a3+b3]
mulps: [a0,a1,a2,a3] * [b0,b1,b2,b3] = [a0*b0, a1*b1, a2*b2, a3*b3]
```

通量极高（0.5 cycles/instruction on Skylake）。

### 水平操作（慢）

同一寄存器内相邻元素相加，需要内部混洗：

```
haddps xmm0, xmm1:
  输入: xmm0=[a0,a1,a2,a3],  xmm1=[b0,b1,b2,b3]
  输出: [a0+a1, a2+a3, b0+b1, b2+b3]
                │
         需要内部shuffle才能实现
```

`haddps` 实际上会被拆解为 `shufps` + `addps`，吞吐量约 **3 cycles**，是垂直操作的6倍慢。

**最优化的4路求和（点积的水平规约）**：

```cpp
// 代码中的实现（test.cpp L33-34）：
sum = _mm_hadd_ps(sum, sum);  // {s0+s1, s2+s3, s0+s1, s2+s3}
sum = _mm_hadd_ps(sum, sum);  // {total, total, total, total}
float result;
_mm_store_ss(&result, sum);   // 只取 lane[0]

// 更快的替代方案（不用 hadd）：
__m128 shuf = _mm_movehdup_ps(sum);    // {s1,s1,s3,s3}
__m128 sums = _mm_add_ps(sum, shuf);   // {s0+s1, -, s2+s3, -}
shuf = _mm_movehl_ps(shuf, sums);      // {s2+s3, s3, s2+s3, s3}
sums = _mm_add_ss(sums, shuf);         // {s0+s1+s2+s3, ...}
```

---

## 六、比较操作与 Mask 技巧

### cmpgt + movemask 模式

```cpp
// 代码（test.cpp L87-90）：
__m128 a = _mm_set_ps(4, 3, 2, 1);  // lane[3..0] = {4,3,2,1}
__m128 b = _mm_set1_ps(2.5f);
__m128 mask = _mm_cmpgt_ps(a, b);   // 每个lane: a>b ? 0xFFFFFFFF : 0x00000000
int result = _mm_movemask_ps(mask);  // 取每个lane的最高位(符号位) → 4bit整数
// lane[0]=1<2.5 → 0,  lane[1]=2<2.5 → 0
// lane[2]=3>2.5 → 1,  lane[3]=4>2.5 → 1
// result = 0b1100 = 12
```

`_mm_movemask_ps` 返回的 bit 布局：

```
bit[3] = lane[3] 的符号位
bit[2] = lane[2] 的符号位
bit[1] = lane[1] 的符号位
bit[0] = lane[0] 的符号位
```

### Mask 的实际应用

```cpp
// 条件赋值（无分支）：
// c[i] = (a[i] > threshold) ? a[i] : 0
__m128 threshold = _mm_set1_ps(0.5f);
__m128 va = _mm_loadu_ps(a + i);
__m128 mask = _mm_cmpgt_ps(va, threshold);
__m128 result = _mm_and_ps(va, mask);      // mask=0 的lane变成0
_mm_storeu_ps(c + i, result);
```

---

## 七、剩余元素处理（Tail Handling）

SIMD 循环步长为4（或8/16），但输入长度 n 不一定是4的倍数，必须处理余数：

```cpp
// 代码（test.cpp L12-19）的标准模式：
int i = 0;
for (; i + 4 <= n; i += 4) {   // 主循环：每次处理4个
    __m128 va = _mm_loadu_ps(a + i);
    __m128 vb = _mm_loadu_ps(b + i);
    _mm_storeu_ps(c + i, _mm_add_ps(va, vb));
}
for (; i < n; i++) c[i] = a[i] + b[i];   // 尾部处理：标量
```

**替代方案（掩码存储，避免尾部标量）**：

```cpp
// 使用 AVX-512 的 maskstore（更现代的方式）
// 或者用覆盖写入（前提是 c 有足够空间）：
// 最后一次SIMD写入允许超出n，只要内存合法
```

---

## 八、本节代码详解（test.cpp）

### vec_add：向量化数组加法

```
输入: float a[n], b[n]
输出: float c[n]，其中 c[i] = a[i] + b[i]

执行流程（n=5为例）：
  i=0: SIMD处理 a[0..3]+b[0..3] → c[0..3]  （4路并行）
  i=4: 标量处理 a[4]+b[4] → c[4]            （剩余1个）
```

### dot_product_sse2：向量点积

```
执行流程（n=8为例）：
  sum寄存器初始化为 [0,0,0,0]
  i=0: sum += a[0..3] * b[0..3]  → sum = [a0b0, a1b1, a2b2, a3b3]
  i=4: sum += a[4..7] * b[4..7]  → sum = [s0+a4b4, s1+a5b5, s2+a6b6, s3+a7b7]
  hadd: sum → [s0+s1, s2+s3, ...]
  hadd: sum → [total, ...]
  movss: 提取 total
```

### SSE2Compare 测试

注意 `_mm_set_ps(4,3,2,1)` 的参数顺序是**从高位到低位**（lane[3]=4, lane[0]=1），而 `_mm_set_epi32` 也是相同顺序。这是常见的混淆源。

---

## 九、性能分析

### 理论峰值 vs 实际

| CPU（Skylake）| 标量加法 | SSE2加法 | 理论加速比 |
|-------------|---------|---------|----------|
| 指令吞吐 | 4 float/cycle | 4 float/cycle | 1x |
| 实际数组加 | ~0.25 float/cycle | ~4 float/cycle | 16x |

（标量受制于循环控制和load-use延迟，SIMD可以充分流水）

### 实际测试预期

```bash
# 构建并运行
cd build && ./phase01_sse2/phase01_sse2_test -v

# 输出示例（SSE2 DotProduct）：
# 纯向量化 n=8 的点积在功能测试中验证正确性
# 较大 n 时 SSE2 点积比标量快约 2-4x（受内存带宽限制）
```

---

## 十、常见陷阱

| 陷阱 | 错误示例 | 正确做法 |
|------|---------|---------|
| 对齐误用 | 对非对齐地址用 `_mm_load_ps` | 通用场景用 `_mm_loadu_ps` |
| set参数顺序 | `_mm_set_ps(a,b,c,d)` 以为 lane[0]=a | lane[0]=d（最后一个参数）|
| 忘记处理尾部 | n=5 只处理4个元素 | 必须加标量尾部循环 |
| hadd误用 | 用2次hadd期望得到正确结果但不理解布局 | 画出每步寄存器状态再写代码 |
| movemask误解 | 认为返回的是float | 返回的是 int，每个bit对应一个lane的符号位 |

---

## 十一、编译与运行

```bash
# 从 cpp_internals/build 目录
cd /home/aoi/AWorkSpace/cpp_internals/build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --target phase01_sse2_test -j$(nproc)
./phase01_simd/phase01_sse2_test

# 查看生成的汇编（确认SIMD指令被使用）
objdump -d -M intel ./phase01_simd/phase01_sse2_test | grep -E "addps|mulps|movups|haddps"

# 需要 SSE2 支持的编译标志
g++ -O2 -msse2 -mfpmath=sse test.cpp
```

---

## 十二、扩展阅读

- Intel Intrinsics Guide: https://www.intel.com/content/www/us/en/docs/intrinsics-guide/
- Agner Fog 指令表: https://agner.org/optimize/
- SIMD寄存器布局可视化工具: https://godbolt.org（选择 x86-64 gcc，加 -O2 -msse2）
