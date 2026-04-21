# Module 04 — SIMD 向量化编程

## 模块概述

本模块系统地介绍 x86 SIMD（Single Instruction Multiple Data）编程，从 SSE2 基础到 AVX2 高级应用，覆盖自动向量化、手写汇编、矩阵计算和实际图像处理场景。

```mermaid
graph TD
    A["Module 04: SIMD 向量化"] --> B["Phase 01: SSE2 基础"]
    A --> C["Phase 02: AVX2 + FMA"]
    A --> D["Phase 03: 自动向量化"]
    A --> E["Phase 04: Intrinsic vs ASM"]
    A --> F["Phase 05: 矩阵乘法"]
    A --> G["Phase 06: 图像处理"]

    B --> B1["XMM 128bit\n_mm_xxx intrinsic\n对齐/mask"]
    C --> C1["YMM 256bit\nFMA 融合乘加\nvzeroupper"]
    D --> D1["编译器条件\n__restrict__\n#pragma ivdep"]
    E --> E1["性能对比\n寄存器分配\n延迟隐藏"]
    F --> F1["Roofline模型\n缓存分块\nAVX2矩阵内核"]
    G --> G1["定点数Q8\n去交错\nthroughput/latency"]
```

---

## SIMD 发展时间线

| 指令集 | 引入年份 | CPU | 寄存器宽度 | 主要特性 |
|--------|---------|-----|-----------|---------|
| MMX | 1997 | Pentium MMX | 64bit | 整数SIMD |
| SSE | 1999 | Pentium III | 128bit | 4×float |
| SSE2 | 2001 | Pentium 4 | 128bit | 2×double + 整数 |
| SSE3/SSSE3 | 2004/2007 | Prescott | 128bit | hadd, shuffle_epi8 |
| SSE4.1/4.2 | 2007/2008 | Penryn | 128bit | blendv, mullo_epi32 |
| AVX | 2011 | Sandy Bridge | 256bit | 8×float, 4×double |
| AVX2 | 2013 | Haswell | 256bit | 256bit整数, FMA, gather |
| AVX-512 | 2016 | Skylake-X | 512bit | 16×float, masking |

---

## 寄存器层次

```
ZMM（512bit，AVX-512）:
┌──────────────────────────────────────────────────────────────────────────┐
│                           ZMM0 (512bit)                                  │
├─────────────────────────────────┬────────────────────────────────────────┤
│         YMM0 (256bit)           │        高256bit                        │
├────────────────┬────────────────┤                                        │
│  XMM0 (128bit) │   高128bit     │                                        │
└────────────────┴────────────────┴────────────────────────────────────────┘

XMM: 4×float 或 2×double 或 16×int8 等
YMM: 8×float 或 4×double 或 32×int8 等
ZMM: 16×float 或 8×double 或 64×int8 等
```

---

## Intrinsic 命名速查

```
前缀:
  _mm_      → 128bit (XMM)
  _mm256_   → 256bit (YMM)
  _mm512_   → 512bit (ZMM)

操作:
  load/loadu/store/storeu/set/set1/setzero
  add/sub/mul/div/fmadd/fnmadd
  cmp/and/or/xor/andnot
  hadd/hsub (水平操作，慢!)
  shuffle/permute/blend/unpack
  cvt (类型转换)
  movemask (提取符号位为整数)

类型后缀:
  _ps  = packed float32    (4 or 8 per reg)
  _pd  = packed float64    (2 or 4 per reg)
  _epi8/16/32/64 = packed signed int
  _epu8/16/32    = packed unsigned int
  _ss  = scalar float32    (只操作 lane[0])
```

---

## 各 Phase 内容索引

| Phase | 文件 | 核心概念 | 关键 API |
|-------|------|---------|---------|
| 01_sse2 | test.cpp | 加法/点积/比较/mask | `_mm_add_ps`, `_mm_hadd_ps`, `_mm_cmpgt_ps`, `_mm_movemask_ps` |
| 02_avx2 | test.cpp | SAXPY/FMA/vzeroupper | `_mm256_fmadd_ps`, `_mm256_set1_ps` |
| 03_auto_vectorize | auto_vec.cpp | __restrict__, ivdep, -fopt-info-vec | 编译器 pragma |
| 04_intrinsic_vs_asm | dot_product.cpp | 三种实现性能对比 | `asm volatile`, clobber list |
| 05_matmul | bench.cpp | 缓存分块, Roofline | `_mm256_fmadd_ps`, `_mm256_set1_ps` |
| 06_image_processing | image.cpp | Q8定点数, 去交错 | `_mm_mullo_epi16`, `_mm_packus_epi16` |

---

## 构建与运行

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . -j$(nproc)

# 运行各 phase 测试
./phase01_simd/phase01_sse2_test
./phase02_simd/phase02_avx2_test
./phase03_simd/phase03_auto_vectorize       # 可执行，非 gtest
./phase04_simd/phase04_intrinsic_vs_asm_test
./phase05_simd/phase05_matmul_test
./phase06_simd/phase06_image_processing_test
```

---

## 性能优化原则总结

1. **优先自动向量化**：加 `__restrict__` + `-O3 -march=native`，检查 `-fopt-info-vec`
2. **自动向量化不够时用 Intrinsic**：比手写汇编更可维护，性能接近
3. **FMA 优先**：`vfmadd` 是双倍 FLOP/cycle
4. **多累加器**：用 4-8 个 YMM 累加器隐藏 FMA 的 4 周期延迟
5. **缓存分块**：对于 N>100 的矩阵运算，分块是必须的
6. **避免 hadd**：水平操作比垂直操作慢 6 倍，最后规约时才用
7. **vzeroupper**：手写 AVX 汇编函数末尾必须加，避免转换惩罚
8. **对齐建议**：热点数据用 `alignas(32)`，通用场景用 `loadu/storeu`
