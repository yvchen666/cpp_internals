# Phase 01 — SSE2 基础

## 一、SIMD 的核心思想

**标量执行**：一条指令，一个数据：
```
add eax, ebx    ; 1个整数相加
```

**SIMD 执行**：一条指令，多个数据（Single Instruction, Multiple Data）：
```
addps xmm0, xmm1  ; 4个float同时相加！
```

```mermaid
graph LR
    subgraph 标量
        S1["a0+b0"] --> S2["a1+b1"] --> S3["a2+b2"] --> S4["a3+b3"]
        S1 -.串行.-> S2 -.串行.-> S3 -.串行.-> S4
    end
    subgraph SIMD SSE2
        V1["[a0,a1,a2,a3] + [b0,b1,b2,b3] = [c0,c1,c2,c3]"]
        V1 -.一条指令并行.-> V1
    end
```

---

## 二、XMM 寄存器布局

16 个 XMM 寄存器（XMM0-XMM15），每个 128 bit：

```
XMM0 (128 bit):
┌─────────────┬─────────────┬─────────────┬─────────────┐
│   float[3]  │   float[2]  │   float[1]  │   float[0]  │  4×float (32bit each)
└─────────────┴─────────────┴─────────────┴─────────────┘
┌───────────────────────────┬───────────────────────────┐
│        double[1]          │        double[0]          │  2×double (64bit each)
└───────────────────────────┴───────────────────────────┘
┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
│15│14│13│12│11│10│ 9│ 8│ 7│ 6│ 5│ 4│ 3│ 2│ 1│ 0│  16×int8
└──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┘
```

---

## 三、SSE2 Intrinsic 命名规则

```
_mm_<op>_<type>

_mm        : 128-bit (SSE/SSE2)
_mm256     : 256-bit (AVX/AVX2)
_mm512     : 512-bit (AVX-512)

op:  add, sub, mul, div, sqrt, max, min, cmp, shuffle, ...
type: ps (packed single), pd (packed double),
      epi32 (packed int32), epi8 (packed int8), ...
```

常用 intrinsic 速查：

| Intrinsic | 作用 | 指令 |
|-----------|------|------|
| `_mm_set1_ps(x)` | 广播 x 到4个float | `movss`+`shufps` |
| `_mm_loadu_ps(p)` | 不对齐加载4 float | `movups` |
| `_mm_load_ps(p)` | 对齐加载4 float（需16B对齐）| `movaps` |
| `_mm_storeu_ps(p,v)` | 不对齐存储 | `movups` |
| `_mm_add_ps(a,b)` | 4 float 相加 | `addps` |
| `_mm_mul_ps(a,b)` | 4 float 相乘 | `mulps` |
| `_mm_hadd_ps(a,b)` | 水平相加 | `haddps` |
| `_mm_dp_ps(a,b,mask)` | dot product | `dpps` |

---

## 四、对齐要求

```cpp
// 对齐加载（地址必须是 16 字节的倍数）
alignas(16) float arr[4] = {1,2,3,4};
__m128 v = _mm_load_ps(arr);    // OK: arr 是 16B 对齐的

// 不对齐加载（任意地址，稍慢）
float arr2[4] = {1,2,3,4};
__m128 v2 = _mm_loadu_ps(arr2); // OK: 但可能慢（取决于 CPU）

// 现代 CPU（Nehalem+）上对齐惩罚几乎为零
// 但 SSE 对齐加载在跨 cache line 时仍有惩罚
```

---

## 五、运行实验

```bash
./phase01_sse2/phase01_sse2_test
```
