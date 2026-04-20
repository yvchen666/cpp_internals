# Phase 06 — 分支预测

## 一、分支预测器的工作原理

现代 CPU 是**超标量流水线**，同时执行多条指令。当遇到条件跳转时，CPU 必须
在知道跳转结果**之前**就预测下一条指令（否则流水线会空转）。

```mermaid
graph LR
    subgraph 流水线阶段
        F[取指 Fetch] --> D[解码 Decode] --> E[执行 Execute] --> W[写回]
    end

    subgraph 分支预测
        BP["分支预测器\nBranch Predictor"] -.预测跳转目标.-> F
        E -.预测正确: 继续.-> W
        E -.预测错误: 流水线冲刷\n惩罚 ~15 cycles.-> F
    end
```

**预测失败惩罚**：约 15-20 个 CPU 周期（流水线需要冲刷并重新取指）。

---

## 二、有序 vs 无序数组的经典实验

```cpp
// 有序数组：if (arr[i] >= 128) sum += arr[i];
// 前半部分全部不跳转，后半部分全部跳转
// → 分支预测器快速学会规律，准确率 ~99%

// 无序数组（随机数据）：
// 分支方向随机 → 预测准确率 ~50%（等同于猜硬币）
// → 每次预测失败损失 ~15 cycles
```

---

## 三、Branchless 编程技巧

用**条件移动（CMOV）**消除分支：

```cpp
// 有分支（可能预测失败）
if (arr[i] >= 128) sum += arr[i];

// 无分支（总是执行，用乘法或条件移动）
sum += arr[i] * (arr[i] >= 128);

// 或用三元运算符（编译器通常生成 cmov）
int val = (arr[i] >= 128) ? arr[i] : 0;
sum += val;
```

对应汇编（Intel 语法）：
```asm
; 有分支版本
cmp  eax, 128
jl   .skip          ; 预测失败 → 冲刷流水线
add  esi, eax
.skip:

; 无分支版本（cmov）
xor  ecx, ecx       ; ecx = 0
cmp  eax, 128
cmovge ecx, eax     ; if eax >= 128, ecx = eax (no branch!)
add  esi, ecx
```

**`cmovge` 是无条件执行的选择指令**，不涉及流水线跳转，完全消除预测失败惩罚。

---

## 四、何时用 Branchless？

| 情况 | 推荐 |
|------|------|
| 分支条件难以预测（随机数据）| Branchless |
| 分支条件可预测（总是 true / 总是 false）| 保留分支（避免额外计算） |
| 分支体很重（函数调用）| 保留分支 |
| 性能关键热点，数据随机 | Branchless |

---

## 五、运行实验

```bash
./phase06_branch_prediction/branch_bench
```

预期输出：
```
=== Branch Prediction Benchmark (N=100000, 1000 reps) ===
Sorted   array (branch):     120 ms  (predictor: ~99% accurate)
Unsorted array (branch):     580 ms  (predictor: ~50% accurate)
Unsorted array (branchless): 145 ms  (no branch, always cmov)

Penalty of unpredictable branches: 4.8x slowdown
Branchless closes the gap: only 1.2x slower than sorted
```
