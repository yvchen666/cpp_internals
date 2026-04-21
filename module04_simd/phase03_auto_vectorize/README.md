# Phase 03 — 自动向量化

## 一、自动向量化概述

**自动向量化（Auto-Vectorization）**：编译器在不修改源代码的情况下，自动将标量循环转换为 SIMD 指令的过程。

```mermaid
flowchart LR
    SRC["标量 C++ 循环"] --> ANA["依赖分析\n别名分析\n循环结构分析"]
    ANA -->|"满足条件"| SIMD["生成 SIMD 指令\nvectorized loop"]
    ANA -->|"条件不满足"| SCALAR["保留标量循环"]
    SIMD --> OBJ[".o 目标文件"]
    SCALAR --> OBJ
```

编译器向量化的三个阶段：
1. **依赖分析**：确认循环迭代间无数据依赖
2. **别名分析**：确认指针互不重叠
3. **代码生成**：选择合适的 SIMD 指令宽度和形式

---

## 二、能被向量化的条件

### 条件 1：无循环携带依赖（Loop-Carried Dependence）

```cpp
// ✓ 可向量化：每次迭代独立
for (int i = 0; i < n; i++)
    c[i] = a[i] + b[i];

// ✗ 不可向量化：a[i] 依赖 a[i-1]（前缀和）
for (int i = 1; i < n; i++)
    a[i] += a[i-1];    // a[i] = a[i] + a[i-1] → 依赖！
```

依赖分类：
```
RAW (Read After Write): a[i] 先写，a[i+1] 再读 → 真依赖，阻止向量化
WAR (Write After Read): 一般不阻止
WAW (Write After Write): 一般不阻止
```

### 条件 2：固定步长（Unit Stride）

```cpp
// ✓ 可向量化：步长=1（连续访问）
for (int i = 0; i < n; i++) c[i] = a[i] + b[i];

// △ 可能向量化（需gather/scatter）：步长固定但>1
for (int i = 0; i < n; i += 2) c[i] = a[i] + b[i];

// ✗ 不规则：间接访问
for (int i = 0; i < n; i++) c[idx[i]] += a[i];  // 写冲突未知
```

### 条件 3：简单控制流

```cpp
// ✓ 可向量化：简单算术
for (int i = 0; i < n; i++) c[i] = a[i] * 2.0f + 1.0f;

// △ 有条件但可向量化（用 blend 指令）：
for (int i = 0; i < n; i++)
    if (b[i] > 0) a[i] = b[i];  // 编译为 blend，不是分支

// ✗ 不可向量化：循环内有函数调用（非内联）
for (int i = 0; i < n; i++) c[i] = sqrt(a[i]);  // sqrt未内联时
// 但：-O3 下 sqrtf 会被 vsqrtps 向量化
```

### 条件 4：无指针别名（No Pointer Aliasing）

```cpp
// ✗ 编译器必须假设 a、b、c 可能重叠（别名）
void add(float* a, float* b, float* c, int n) {
    for (int i = 0; i < n; i++) c[i] = a[i] + b[i];
}
// 如果 c == a+1，则 c[0]=a[0]+b[0] 会改变 a[1]，产生依赖！

// ✓ 加 __restrict__ 告诉编译器无别名：
void add(float* __restrict__ a, float* __restrict__ b,
         float* __restrict__ c, int n) {
    for (int i = 0; i < n; i++) c[i] = a[i] + b[i];
}
// 编译器确信无别名 → 生成向量化代码
```

---

## 三、`__restrict__` 关键字详解

### 作用

`__restrict__` 是 C 的 `restrict` 关键字在 C++ 中的 GCC/Clang 扩展，**承诺该指针是访问该内存的唯一途径**（在该函数作用域内）。

```cpp
// auto_vec.cpp 中的示例（L9-16）：
void add_arrays(const float* __restrict__ a,
                const float* __restrict__ b,
                float* __restrict__ c, int n) {
    for (int i = 0; i < n; i++)
        c[i] = a[i] + b[i];
    // 结果：g++ -O3 -march=native 生成 vmovups + vaddps
}
```

### 向量化前后的汇编对比

```asm
; 没有 __restrict__（-O3 也只能保守处理）：
; 编译器可能生成：检查运行时别名 + 向量/标量两套代码
; 或者直接退出向量化

; 有 __restrict__（-O3 -mavx2）：
.loop:
    vmovups  ymm0, [rsi + rcx*4]    ; 加载 a[i..i+7]
    vmovups  ymm1, [rdx + rcx*4]    ; 加载 b[i..i+7]
    vaddps   ymm0, ymm0, ymm1       ; 8路并行加法
    vmovups  [rdi + rcx*4], ymm0    ; 存储 c[i..i+7]
    add      rcx, 8
    cmp      rcx, r8
    jl       .loop
```

---

## 四、`#pragma GCC ivdep`：断言无依赖

当编译器无法自动判断是否有依赖时，可以用 pragma 强制告知：

```cpp
// auto_vec.cpp L26-30：
void conditional_fill(float* a, const float* b, int n) {
    #pragma GCC ivdep
    for (int i = 0; i < n; i++)
        if (b[i] > 0) a[i] = b[i];
}
```

`ivdep` = "**i**gnore **v**ector **dep**endencies"：
- 告诉编译器：**我保证这个循环的迭代间没有依赖**
- 编译器相信你，跳过依赖检查，直接生成向量化代码
- **如果你说谎（实际有依赖），结果未定义！**

等价的 Clang 写法：
```cpp
#pragma clang loop vectorize(enable)
#pragma clang loop vectorize_width(8)
```

---

## 五、用 `-fopt-info-vec` 查看向量化报告

```bash
# 查看哪些循环被向量化，哪些没有
g++ -O3 -march=native -fopt-info-vec auto_vec.cpp -o auto_vec
# 输出示例：
# auto_vec.cpp:13:5: optimized: loop vectorized using 32 byte vectors
# auto_vec.cpp:21:5: missed: couldn't vectorize loop
# auto_vec.cpp:21:5: missed: not vectorized: complicated access pattern

# 更详细的报告：
g++ -O3 -march=native -fopt-info-vec-missed auto_vec.cpp -o auto_vec
# 输出每个未向量化循环的具体原因

# GCC 的向量化报告级别：
# -fopt-info-vec          只显示向量化成功的
# -fopt-info-vec-missed   只显示向量化失败的
# -fopt-info-vec-all      全部
# -fopt-info-all-missed   所有优化失败的
```

---

## 六、阻止向量化的常见原因及解决方法

| 原因 | 示例 | 解决方法 |
|------|------|---------|
| 指针别名 | `void f(float* a, float* b)` | 加 `__restrict__` |
| 循环携带依赖 | `a[i] += a[i-1]` | 算法重构（scan并行算法）|
| 非连续访问 | `c[idx[i]] += a[i]` | 重排数据结构 |
| 循环计数未知上界 | `while (!done)` | 改为 `for` 且上界已知 |
| 有不可内联函数调用 | `c[i] = my_func(a[i])` | 将 my_func 定义为 inline |
| 数据类型不一致 | `int` 和 `float` 混用 | 统一类型 |
| 循环有提前退出 | `if (...) break;` | 将条件移出循环 |
| 循环体太复杂 | 超过编译器代价模型阈值 | 拆分循环 |

### 前缀和的向量化替代

```cpp
// 不可向量化的前缀和：
for (int i = 1; i < n; i++) a[i] += a[i-1];

// 并行前缀和（可向量化）：
// 第1步：局部前缀和（8个元素为一块）
// 第2步：块间累加（标量）
// 第3步：加入块偏移（可向量化）
// → 代码复杂度增加，但可向量化
```

---

## 七、循环变换优化技术

### 循环分裂（Loop Fission）

```cpp
// 原始（混用不同访问模式，难以向量化）：
for (int i = 0; i < n; i++) {
    a[i] = b[i] + 1;
    c[i] = a[i] * 2;    // 依赖上一行的 a[i] 赋值
}

// 分裂后（每个循环独立向量化）：
for (int i = 0; i < n; i++) a[i] = b[i] + 1;  // ✓ 向量化
for (int i = 0; i < n; i++) c[i] = a[i] * 2;  // ✓ 向量化
```

### 循环合并（Loop Fusion）

```cpp
// 两个独立循环 → 合并提升缓存局部性
for (int i = 0; i < n; i++) sum1 += a[i];
for (int i = 0; i < n; i++) sum2 += b[i];
// 合并为：
for (int i = 0; i < n; i++) { sum1 += a[i]; sum2 += b[i]; }
// → 减少内存流量（a[i] 已在缓存时顺便处理 b[i]）
```

---

## 八、GCC 向量化能力边界

### 支持向量化的场景

```cpp
// ✓ 简单算术
for (int i = 0; i < n; i++) c[i] = a[i] + b[i];

// ✓ 数学函数（-O3 + -ffast-math）
for (int i = 0; i < n; i++) c[i] = sqrtf(a[i]);  // → vsqrtps

// ✓ 条件赋值（blend）
for (int i = 0; i < n; i++) c[i] = (a[i] > 0) ? a[i] : 0;

// ✓ 归约（reduction）
float sum = 0;
for (int i = 0; i < n; i++) sum += a[i];  // → 向量累加 + 最后规约
```

### 不支持的场景

```cpp
// ✗ 间接写（scatter）
for (int i = 0; i < n; i++) out[idx[i]] = in[i];

// ✗ 字符串操作（strlen等）
// ✗ 递归
// ✗ 复杂的控制流（多次 break/continue）
// ✗ 虚函数调用
```

---

## 九、实验：观察自动向量化效果

```bash
cd /home/aoi/AWorkSpace/cpp_internals

# 编译并查看向量化报告
g++ -O3 -march=native -fopt-info-vec-all \
    module04_simd/phase03_auto_vectorize/auto_vec.cpp \
    -o /tmp/auto_vec 2>&1 | head -30

# 对比 O0 和 O3 的汇编
g++ -O0 -S -masm=intel module04_simd/phase03_auto_vectorize/auto_vec.cpp -o /tmp/O0.s
g++ -O3 -march=native -S -masm=intel module04_simd/phase03_auto_vectorize/auto_vec.cpp -o /tmp/O3.s

# 查看 O3 版是否使用了 SIMD 指令
grep -E "vaddps|vmovups|vbroadcast" /tmp/O3.s

# 运行
/tmp/auto_vec
```

---

## 十、总结：自动向量化检查清单

```
□ 循环步长为1（连续内存访问）
□ 循环计数在循环开始前已知
□ 无循环携带依赖（每次迭代独立）
□ 指针加了 __restrict__（或编译器能推断无别名）
□ 循环体只有简单算术 + load/store
□ 没有不可内联的函数调用
□ 没有 break/continue（或已转换为无分支形式）
□ 数据类型统一（不混用 int/float）
□ 使用 -O2/-O3 编译（-O0/-O1 默认不向量化）
□ 使用 -march=native 或 -mavx2 启用目标指令集
```

---

## 十一、`-ffast-math` 的影响

```bash
# 默认：严格 IEEE 754，不重排浮点运算
g++ -O3 -march=native auto_vec.cpp

# -ffast-math：允许重排浮点（可能改变结果）
g++ -O3 -march=native -ffast-math auto_vec.cpp

# -ffast-math 启用的优化：
# -fno-signaling-nans   忽略 NaN 信号
# -ffinite-math-only    假设无 inf/NaN
# -fno-rounding-math    固定舍入模式
# -fassociative-math    允许 (a+b)+c → a+(b+c)  ← 关键！向量化规约
# -freciprocal-math     a/b → a*(1/b)
```

浮点规约的向量化依赖 `-ffast-math`：
```cpp
// 没有 -ffast-math：编译器不敢改变求和顺序（浮点加法不满足结合律）
float sum = 0;
for (int i = 0; i < n; i++) sum += a[i];
// → 标量（保证顺序）

// 有 -ffast-math：
// → 4路或8路并行累加，最后规约（顺序不同，但结果接近）
```
