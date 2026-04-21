# Phase 04 — 线性扫描寄存器分配

## 概述

本 Phase 实现 Poletto & Sarkar 1999 年提出的**线性扫描寄存器分配**算法。寄存器分配是编译器中最重要的优化之一：把频繁访问的值保留在寄存器而非内存中，可以将性能提升 5-100 倍。线性扫描算法在 JIT 编译器中被广泛应用（Java HotSpot、V8 Crankshaft、LLVM 的 greedy allocator）。

---

## 1. 为什么寄存器分配如此重要

### 1.1 寄存器 vs 内存访问延迟

```
访问位置              延迟
─────────────────────────────────
寄存器 (RAX, RBX...)  0 延迟（随指令使用）
L1 缓存               ~4 周期
L2 缓存               ~12 周期
L3 缓存               ~40 周期
主内存                ~200 周期

寄存器 vs 主内存: 差距约 200 倍！
```

### 1.2 溢出（Spill）的代价

当寄存器不够用时，需要把某个值"溢出"到栈内存：

```
有寄存器分配:                 没有寄存器分配（全部溢出到栈）:
  add rax, rcx    // 1 指令    mov rax, [rbp-8]   // 从栈读 a
                              mov rcx, [rbp-16]  // 从栈读 b
                              add rax, rcx       // 相加
                              mov [rbp-24], rax  // 写回栈

每次运算多 2-3 次内存操作，在内存密集的代码中性能差 5-10 倍
```

---

## 2. 活跃区间（Live Interval）

### 2.1 什么是活跃区间

虚拟寄存器（Virtual Register，vreg）的**活跃区间 [start, end]**：
- `start`：该虚拟寄存器**第一次被定义**（赋值）的指令编号
- `end`：该虚拟寄存器**最后一次被使用**的指令编号

```cpp
struct Interval {
    int vreg;   // 虚拟寄存器编号（编译器内部的临时变量编号）
    int start;  // 第一次定义的指令编号
    int end;    // 最后一次使用的指令编号
};
```

### 2.2 活跃区间示例

```
指令序列:
  0: v1 = a + b      → v1 start=0
  1: v2 = v1 * 2     → v2 start=1; v1 end=1（最后一次用 v1）
  2: v3 = c - d      → v3 start=2
  3: v4 = v2 + v3    → v4 start=3; v2 end=3, v3 end=3
  4: return v4       → v4 end=4

活跃区间:
  v1: [0, 1]  (定义在0，最后用在1)
  v2: [1, 3]  (定义在1，最后用在3)
  v3: [2, 3]  (定义在2，最后用在3)
  v4: [3, 4]  (定义在3，最后用在4)
```

### 2.3 区间重叠意味着需要不同寄存器

```
v2: [1, 3]  ──────────────────
v3: [2, 3]          ──────────

在指令 2 和 3 处，v2 和 v3 同时活跃
→ 它们必须分配到不同的物理寄存器（或有一个溢出到栈）

v1: [0, 1]  ─────
v3: [2, 3]          ──────────

v1 和 v3 不重叠
→ 可以共用同一个物理寄存器！（v1 结束后 v3 才开始）
```

---

## 3. 线性扫描算法

### 3.1 算法思路

```
关键思想：
1. 按 start 排序所有区间（扫描顺序）
2. 维护一个"活跃集合"（当前活跃但未分配完的区间）
3. 对每个新区间：
   a. 先过期已结束的区间（释放它们占用的物理寄存器）
   b. 若有空闲物理寄存器，分配给当前区间
   c. 若无空闲寄存器，选择"溢出代价最小"的区间溢出到栈
```

### 3.2 代码流程

```cpp
vector<Allocation> allocate(vector<Interval> intervals) {
    // 步骤 1：按 start 升序排序
    sort(intervals, by_start);

    vector<Allocation> result;

    for (auto& interval : intervals) {
        // 步骤 2：过期 end < interval.start 的活跃区间
        expire_old_intervals(interval, result);

        if (free_regs_.empty()) {
            // 步骤 3c：无空闲寄存器，溢出
            spill_at(interval, result);
        } else {
            // 步骤 3b：分配空闲寄存器
            int preg = free_regs_.back();
            free_regs_.pop_back();
            result.push_back({interval.vreg, preg, -1});
            active_.push_back(interval);
        }
    }
    return result;
}
```

### 3.3 过期旧区间（expire_old_intervals）

```cpp
void expire_old_intervals(const Interval& cur, vector<Allocation>& result) {
    // 移除所有 end < cur.start 的活跃区间（它们已经不再活跃）
    active_.erase(
        remove_if(active_, [&](const Interval& i) {
            if (i.end < cur.start) {
                // 找到该 vreg 的分配，归还其物理寄存器
                for (auto& a : result) {
                    if (a.vreg == i.vreg && a.preg >= 0) {
                        free_regs_.push_back(a.preg);  // 归还！
                        break;
                    }
                }
                return true;  // 从活跃集合移除
            }
            return false;
        }),
        active_.end());
}
```

### 3.4 溢出策略（spill_at）

当没有空闲寄存器时，选择**活跃集合中 end 最大（活跃时间最长）**的区间溢出：

```cpp
void spill_at(const Interval& cur, vector<Allocation>& result) {
    // 找活跃区间中 end 最大的
    auto it = max_element(active_, [](a, b){ return a.end < b.end; });

    if (it->end > cur.end) {
        // 把 it 溢出（它的活跃时间更长，溢出它更"划算"）
        // 把 it 的物理寄存器"偷"给 cur
        int stolen_preg = ...;
        result[it->vreg].preg = -1;
        result[it->vreg].spill_slot = spill_count_++;
        result.push_back({cur.vreg, stolen_preg, -1});
        active_.erase(it);
        active_.push_back(cur);
    } else {
        // cur 的活跃时间更长，溢出 cur 自己
        result.push_back({cur.vreg, -1, spill_count_++});
    }
}
```

**为什么溢出活跃时间最长的区间？**

直觉：活跃时间短的区间很快就释放寄存器，不如留着；活跃时间长的区间溢出后，在它活跃的整段时间内都不需要物理寄存器，腾出空间给其他区间。

---

## 4. 算法执行示例

### 4.1 问题输入

```
物理寄存器数量: 2 (preg 0 和 preg 1)

虚拟寄存器活跃区间:
  v0: [0, 4]
  v1: [1, 3]
  v2: [2, 5]
  v3: [4, 7]

排序后（按 start）：v0, v1, v2, v3（已排好）
初始状态: free_regs = [0, 1], active = []
```

### 4.2 逐步执行

```
处理 v0 [0,4]:
  expire: active 为空，无过期
  free_regs=[0,1] 非空
  分配 preg=1（取 back）
  active=[v0], free_regs=[0]
  result: {v0→1}

处理 v1 [1,3]:
  expire: active=[v0(end=4)], 4 >= 1，不过期
  free_regs=[0] 非空
  分配 preg=0
  active=[v0,v1]（按end排序: v1(3),v0(4)）, free_regs=[]
  result: {v0→1, v1→0}

处理 v2 [2,5]:
  expire: v1.end=3 >= 2, v0.end=4 >= 2，都不过期
  free_regs=[] 空！需要溢出
  active中end最大的: v0(end=4)和v2自身比较: v0.end(4) < v2.end(5)
  溢出v0（v0比v2活跃时间短? 不对: 4 < 5，所以v0.end < v2.end）
  → v2.end=5 > v0.end=4? 不是! 5>4，所以溢出v0
  等等，spill_at逻辑: 找active中end最大的（v0.end=4）
  it->end(4) > cur.end(5)? 4 > 5? 否！
  所以溢出 cur(v2)
  result: {v0→1, v1→0, v2→spill_slot=0}

处理 v3 [4,7]:
  expire: v1.end=3 < 4, 过期! 归还 preg=0
  active=[v0], free_regs=[0]
  分配 preg=0
  result: {v0→1, v1→0, v2→spill, v3→0}
```

### 4.3 最终分配

```
v0 → preg 1   （整个 [0,4] 都在 preg 1）
v1 → preg 0   （[1,3] 在 preg 0）
v2 → spill 0  （[2,5] 溢出到栈，slot 0）
v3 → preg 0   （[4,7] 复用了 v1 释放的 preg 0）
```

---

## 5. 线性扫描 vs 图着色

### 5.1 图着色寄存器分配

```
1. 构建干涉图（Interference Graph）：
   若两个 vreg 同时活跃，在图中连一条边

2. 为图的节点着色，颜色数 = 物理寄存器数
   同一条边的两端节点颜色不同

3. 若无法着色（NP 完全问题），溢出一个节点
```

### 5.2 对比

| 特性 | 线性扫描 | 图着色 |
|------|---------|--------|
| 时间复杂度 | O(n log n) | O(n²) 或更差 |
| 结果质量 | 较好 | 最优（理论上） |
| 适用场景 | JIT（速度优先） | AOT（质量优先） |
| 实现复杂度 | 简单 | 复杂 |
| 典型用途 | Java HotSpot Server JIT, V8 Crankshaft | GCC, LLVM（AOT） |

---

## 6. 溢出到栈的代码生成

溢出的虚拟寄存器需要在使用前从栈加载，使用后保存到栈：

```asm
; v2 被溢出到 [rbp - 16]（spill_slot=0, 每个 slot 占 8 字节）
; 使用 v2 之前：
  mov rax, [rbp - 16]   ; 从栈加载

; v2 被定义后：
  mov [rbp - 16], rax   ; 保存到栈
```

溢出的开销：每次读/写 v2 都多了 1 次内存访问（约 4-200 周期，取决于缓存命中）。

---

## 7. 活跃集合需要按 end 排序

```cpp
// 分配完后，活跃集合按 end 保持排序
sort(active_, by_end);

// 为什么需要排序？
// expire_old_intervals 需要快速找到所有 end < cur.start 的区间
// spill_at 需要找 end 最大的区间
// 排好序后这两个操作都是 O(1) 或 O(k)（k = 活跃区间数）
```

---

## 8. 实际编译器中的改进

### 8.1 分裂活跃区间（Live Range Splitting）

如果一个活跃区间很长但中间有一段不使用，可以把它分裂成多个短区间，降低寄存器压力：

```
v0: [0, 100]  → 分裂为 v0a: [0, 10] + v0b: [90, 100]
中间 10-90 可以溢出（或根本不分配），大大减少寄存器压力
```

### 8.2 溢出代价（Spill Cost）启发式

不是简单选 end 最大的，而是考虑实际执行频率：

```
spill_cost = 使用频率 / 区间长度
(循环内使用的变量代价高，应避免溢出)
```

### 8.3 二次机会（Second Chance）

被溢出的区间如果以后有空闲寄存器，可以重新装入（reload）：

```
v5 在指令 10 被溢出
指令 50 时，v3 过期，寄存器释放
检测到 v5 到指令 80 才结束 → 把 v5 从栈重新装入寄存器
```

---

## 9. 实验示例

### 9.1 验证分配正确性

```cpp
LinearScanAllocator alloc(2);  // 2 个物理寄存器

vector<Interval> intervals = {
    {0, 0, 4},   // v0: [0,4]
    {1, 1, 3},   // v1: [1,3]
    {2, 2, 5},   // v2: [2,5]
    {3, 4, 7},   // v3: [4,7]
};

auto result = alloc.allocate(intervals);

// 验证：同时活跃的区间没有分配到同一物理寄存器
for (auto& a : result) {
    printf("v%d → %s\n", a.vreg,
        a.preg >= 0 ? ("preg " + to_string(a.preg)).c_str() : "spill");
}
```

### 9.2 测试溢出行为

```cpp
// 3 个同时活跃的虚拟寄存器，但只有 2 个物理寄存器
// 预期：其中一个被溢出
LinearScanAllocator alloc(2);
vector<Interval> intervals = {
    {0, 0, 10},  // v0
    {1, 0, 10},  // v1
    {2, 0, 10},  // v2（与 v0, v1 完全重叠）
};
auto result = alloc.allocate(intervals);
assert(alloc.spill_count() == 1);  // 恰好一个溢出
```

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 按 start 排序输入 | 线性扫描的核心前提 |
| 活跃集合按 end 排序 | 快速过期和找最大 end |
| 过期：end < cur.start | 严格小于（不是 <=）|
| 溢出活跃时间更长的 | it->end > cur.end 时溢出 it，否则溢出 cur |
| 溢出是 spill_slot 索引 | 转换为实际栈偏移时乘以 8 |
| n_pregs 个物理寄存器 | 最多同时有 n_pregs 个活跃分配 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase04_reg_alloc/test_reg_alloc
```
