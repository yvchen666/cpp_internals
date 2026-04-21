# Phase 04 — Intrinsic vs 手写汇编

## 一、三种向量化策略对比

实现同一计算（向量点积）的三种方式：

```mermaid
graph TD
    A["点积计算需求"] --> B["方式1: 标量 C++"]
    A --> C["方式2: AVX2 Intrinsic"]
    A --> D["方式3: 手写 AVX2 汇编"]
    B --> B1["编译器完全控制\n可读性最强\n性能依赖编译器优化"]
    C --> C1["程序员控制SIMD\n编译器控制寄存器分配\n可读性中等"]
    D --> D1["程序员完全控制\n可读性最差\n维护成本最高"]
```

---

## 二、标量实现（基准）

```cpp
// dot_product.cpp L13-16
float dot_scalar(const float* a, const float* b, int n) {
    float s = 0;
    for (int i = 0; i < n; i++) s += a[i] * b[i];
    return s;
}
```

**编译器在 -O3 下的行为**：
- 会自动向量化（如果加 `-ffast-math`）
- 没有 `__restrict__` 时可能生成运行时别名检查
- 通常会展开 2-4 次（unroll）减少循环开销

---

## 三、AVX2 Intrinsic 实现

```cpp
// dot_product.cpp L20-33
float dot_avx2(const float* a, const float* b, int n) {
    __m256 sum = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8)
        sum = _mm256_fmadd_ps(_mm256_loadu_ps(a+i),
                              _mm256_loadu_ps(b+i), sum);
    // 水平规约（8→1）
    __m128 lo  = _mm256_castps256_ps128(sum);
    __m128 hi  = _mm256_extractf128_ps(sum, 1);
    __m128 s4  = _mm_add_ps(lo, hi);
    __m128 s2  = _mm_hadd_ps(s4, s4);
    __m128 s1  = _mm_hadd_ps(s2, s2);
    float result; _mm_store_ss(&result, s1);
    for (; i < n; i++) result += a[i] * b[i];
    return result;
}
```

### Intrinsic 的本质

Intrinsic 是对底层汇编指令的 C 语言封装，**不是函数调用**：

```
_mm256_fmadd_ps(a, b, c)
        ↓ 编译器展开为
vfmadd213ps ymm0, ymm1, ymm2
```

编译器**可以**对 intrinsic 做以下优化：
- 寄存器分配（不一定用你写的寄存器顺序）
- 指令调度（reorder 以隐藏延迟）
- 常量折叠（`_mm256_set1_ps(0)` → `vxorps`）
- 公共子表达式消除

---

## 四、手写 AVX2 汇编实现

```cpp
// dot_product.cpp L37-65
float dot_avx2_asm(const float* a, const float* b, int n) {
    float result = 0;
    int m = n & ~7;  // 向下取整到8的倍数
    asm volatile (
        "vpxor %%ymm0, %%ymm0, %%ymm0\n"          // 清零累加器
        "xor %%rcx, %%rcx\n"                       // i = 0
        "1:\n"                                      // 循环标签
        "cmp %[m], %%ecx\n"                        // i < m ?
        "jge 2f\n"                                  // 否则跳转
        "vmovups (%[a], %%rcx, 4), %%ymm1\n"       // ymm1 = a[i..i+7]
        "vmovups (%[b], %%rcx, 4), %%ymm2\n"       // ymm2 = b[i..i+7]
        "vfmadd231ps %%ymm1, %%ymm2, %%ymm0\n"    // ymm0 += ymm1 * ymm2
        "add $8, %%ecx\n"                          // i += 8
        "jmp 1b\n"
        "2:\n"
        // 水平规约
        "vextractf128 $1, %%ymm0, %%xmm1\n"       // xmm1 = ymm0[高128]
        "vaddps %%xmm1, %%xmm0, %%xmm0\n"         // xmm0 += xmm1
        "vhaddps %%xmm0, %%xmm0, %%xmm0\n"
        "vhaddps %%xmm0, %%xmm0, %%xmm0\n"
        "vmovss %%xmm0, %[result]\n"               // 存到 result
        "vzeroupper\n"                              // 清除 YMM 高位！
        : [result] "=m"(result)
        : [a] "r"(a), [b] "r"(b), [m] "r"(m)
        : "rcx", "ymm0", "ymm1", "ymm2", "xmm0", "xmm1", "memory"
    );
    for (int i = m; i < n; i++) result += a[i] * b[i];
    return result;
}
```

### GCC 内联汇编语法解析

```
asm volatile (
    "汇编代码"          ← AT&T 或 Intel 语法
    : 输出约束          ← "=m"(var) = 内存输出, "=r"(var) = 寄存器输出
    : 输入约束          ← "r"(ptr) = 寄存器输入, "m"(var) = 内存输入
    : 破坏列表          ← 列出被修改的寄存器（必须完整！）
);

约束符号：
  "r"  = 任意通用寄存器
  "m"  = 内存操作数
  "=m" = 输出到内存
  "=r" = 输出到寄存器
  "%%" = 寄存器名称（AT&T语法用%前缀）
  %[name] = 命名操作数（推荐，可读性强）
```

**破坏列表（clobber list）**非常关键：
```
: "rcx", "ymm0", "ymm1", "ymm2", "xmm0", "xmm1", "memory"
```
- 未列出被修改的寄存器 → 编译器无法正确保存/恢复 → **不可预测的 bug**
- `"memory"` 告诉编译器内存可能被修改 → 防止代码重排

---

## 五、性能对比分析

### 理论性能

| 实现 | 每次迭代 FLOP | SIMD宽度 | 理论峰值加速 |
|------|------------|---------|-----------|
| 标量 | 2 (mul+add) | 1 | 1x |
| AVX2 intrinsic | 2×8=16 (FMA×8) | 8 | 8x |
| AVX2 汇编 | 2×8=16 | 8 | 8x |

### 实际基准测试（N=1M floats）

```
=== Dot Product Benchmark (N=1048576) ===
  scalar:               X.XXX ms
  avx2 intrinsic:       X.XXX ms
  avx2 asm:             X.XXX ms
```

**关键观察**：intrinsic 版和汇编版性能接近，有时 intrinsic 更快，因为编译器做了更好的指令调度。

---

## 六、为什么 Intrinsic 有时比手写汇编快

### 编译器的寄存器分配优势

```cpp
// 手写汇编：固定使用 ymm0, ymm1, ymm2
// → 如果循环展开 2 次，需要手动管理 ymm0-ymm5
// → 容易造成寄存器压力（register pressure）

// Intrinsic：编译器自动分配寄存器
// → 编译器可以自动展开循环并使用 ymm0-ymm15 全部16个寄存器
// → 隐藏 FMA 的 4 周期延迟（用更多累加器流水线化）
```

### FMA 的延迟隐藏

```
FMA 的延迟 = 4 cycles
如果只有一个累加器：

  iter 0: vfmadd ymm0, ymm1, ymm2  ← 发射
  iter 1: vfmadd ymm0, ...          ← 等待 ymm0 就绪！stall 3 cycles
  ...
  实际吞吐：4 cycles/iteration

如果有 4 个累加器（编译器自动优化）：
  iter 0: vfmadd ymm0, ymm1, ymm2  ← 发射 (ymm0 pipeline 1)
  iter 1: vfmadd ymm3, ymm4, ymm5  ← 发射 (ymm3 pipeline 2)
  iter 2: vfmadd ymm6, ymm7, ymm8  ← 发射 (ymm6 pipeline 3)
  iter 3: vfmadd ymm9, ...          ← 发射 (ymm9 pipeline 4)
  iter 4: vfmadd ymm0, ...          ← ymm0 已就绪！无 stall
  实际吞吐：0.5 cycles/iteration（Skylake 有2个FMA执行单元）
```

手写汇编版只用了 `ymm0` 一个累加器，无法充分利用 FMA 流水线。

### 多累加器的 Intrinsic 优化版本

```cpp
// 手动展开 4 路累加器（更接近峰值性能）：
float dot_avx2_unrolled(const float* a, const float* b, int n) {
    __m256 s0 = _mm256_setzero_ps();
    __m256 s1 = _mm256_setzero_ps();
    __m256 s2 = _mm256_setzero_ps();
    __m256 s3 = _mm256_setzero_ps();
    int i = 0;
    for (; i + 32 <= n; i += 32) {
        s0 = _mm256_fmadd_ps(_mm256_loadu_ps(a+i),    _mm256_loadu_ps(b+i),    s0);
        s1 = _mm256_fmadd_ps(_mm256_loadu_ps(a+i+8),  _mm256_loadu_ps(b+i+8),  s1);
        s2 = _mm256_fmadd_ps(_mm256_loadu_ps(a+i+16), _mm256_loadu_ps(b+i+16), s2);
        s3 = _mm256_fmadd_ps(_mm256_loadu_ps(a+i+24), _mm256_loadu_ps(b+i+24), s3);
    }
    // 合并4个累加器
    s0 = _mm256_add_ps(s0, s1);
    s2 = _mm256_add_ps(s2, s3);
    s0 = _mm256_add_ps(s0, s2);
    // 水平规约...
}
```

---

## 七、何时选择哪种方式

```mermaid
flowchart TD
    A["需要 SIMD 优化"] --> B{"编译器自动向量化是否满足需求？"}
    B -->|"是（-O3 + 正确限定词）"| C["自动向量化 ✓\n最省力"]
    B -->|"否"| D{"需要精确控制指令？"}
    D -->|"否（大多数情况）"| E["Intrinsic ✓\n推荐方案"]
    D -->|"是（极少情况）"| F{"是否有充分理由？"}
    F -->|"是（特殊寄存器分配/指令序列）"| G["手写汇编 ⚠️\n最后手段"]
    F -->|"否"| E
```

**推荐优先级**：自动向量化 > Intrinsic > 手写汇编

**选择手写汇编的理由（很少见）**：
1. 需要使用特殊的 CPUID 特性检测代码
2. 需要精确控制指令序列（如微架构特定的 nop 填充）
3. 嵌入式/内核代码中无法使用 C++ 标准库
4. 编译器 bug 导致 intrinsic 生成错误代码

---

## 八、基准测试方法论

### 代码中的基准测试设计

```cpp
// dot_product.cpp L76-91
auto bench = [&](auto fn, const char* name) {
    volatile float dummy = fn(a.data(), b.data(), N);  // warm up
    auto t0 = Clock::now();
    for (int r = 0; r < 20; r++) dummy = fn(a.data(), b.data(), N);
    double t = ms(Clock::now()-t0).count() / 20;
    printf("  %-20s %.3f ms\n", name, t);
    (void)dummy;
};
```

**关键设计**：
1. **Warmup**：第一次调用 `fn` 热身缓存，不计入计时
2. **volatile dummy**：防止编译器将整个计算优化掉（dead code elimination）
3. **多次迭代取平均**：减少计时噪声
4. **`(void)dummy`**：防止 "unused variable" 警告

### 常见基准测试错误

```cpp
// 错误1：没有 volatile，编译器可能优化掉整个计算
float result = dot_avx2(a.data(), b.data(), N);
// 如果 result 之后未使用，整个 dot_avx2 可能被消除！

// 错误2：没有 warmup，第一次测量包含缓存 miss
auto t0 = Clock::now();
float r = dot_avx2(a.data(), b.data(), N);  // 数据可能不在L1/L2

// 错误3：迭代次数太少
for (int r = 0; r < 3; r++) ...  // 3次不够，方差大

// 正确做法：
volatile float dummy;
dummy = fn(data, N);          // warmup
auto t0 = Clock::now();
for (int r = 0; r < 100; r++) dummy = fn(data, N);
double t = elapsed / 100;
```

---

## 九、运行与分析

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase04_intrinsic_vs_asm/phase04_intrinsic_vs_asm_test

# 查看三种实现生成的汇编并对比：
objdump -d -M intel ./phase04_intrinsic_vs_asm/phase04_intrinsic_vs_asm_test \
    | grep -A 30 "dot_scalar"

# 特别关注：
# - dot_avx2 是否使用了 FMA 指令（vfmadd）
# - 编译器是否自动展开了循环（unroll）
# - 两种实现的指令序列差异
objdump -d -M intel ./phase04_intrinsic_vs_asm/phase04_intrinsic_vs_asm_test \
    | grep -E "vfmadd|vaddps|vmovups" | head -40
```

---

## 十、总结

| 维度 | 标量 | Intrinsic | 手写汇编 |
|------|------|-----------|---------|
| 开发效率 | 最高 | 中等 | 最低 |
| 可读性 | 最好 | 中等 | 最差 |
| 可移植性 | 最强 | 中等（平台相关）| 最差 |
| 性能上限 | 低（需编译器支持）| 高（编译器优化寄存器）| 高（手动控制）|
| 调试难度 | 最低 | 中等 | 最高 |
| **推荐度** | ✓✓✓ | ✓✓✓ | ✓（仅特殊情况）|

**最终结论**：在现代编译器（GCC 10+/Clang 12+）下，经过正确优化的 intrinsic 代码（多累加器展开）通常能达到手写汇编 95% 以上的性能，同时保留 C++ 的可读性和可维护性。
