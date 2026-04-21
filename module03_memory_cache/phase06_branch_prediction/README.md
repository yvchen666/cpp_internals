# Phase 06 — 分支预测：流水线的隐形成本

## 目录

1. [超标量流水线与分支预测的必要性](#一超标量流水线与分支预测的必要性)
2. [分支预测器的硬件实现](#二分支预测器的硬件实现)
3. [静态预测 vs 动态预测](#三静态预测-vs-动态预测)
4. [数据依赖的分支：排序后为何更快](#四数据依赖的分支排序后为何更快)
5. [代码深度解析](#五代码深度解析)
6. [无分支编程技巧](#六无分支编程技巧)
7. [__builtin_expect 的使用](#七__builtin_expect-的使用)
8. [循环退出的预测误差](#八循环退出的预测误差)
9. [间接跳转预测：虚函数的代价](#九间接跳转预测虚函数的代价)
10. [编译与运行实验](#十编译与运行实验)
11. [perf 分析分支预测](#十一perf-分析分支预测)
12. [何时用分支，何时用无分支](#十二何时用分支何时用无分支)
13. [总结](#十三总结)

---

## 一、超标量流水线与分支预测的必要性

### 1.1 流水线基础

现代 CPU 使用深度流水线（Pipeline）将指令执行分解为多个阶段，每个阶段同时处理不同指令：

```
指令流水线（简化，实际可达 14~20 阶段）：

时间 →
         t=1   t=2   t=3   t=4   t=5   t=6   t=7
指令 1:  取指  解码  执行  访存  写回
指令 2:        取指  解码  执行  访存  写回
指令 3:              取指  解码  执行  访存  写回
...

在 t=4 时，流水线同时处理指令 1（访存）、指令 2（执行）、指令 3（解码）
→ 理想情况：每时钟周期完成一条指令（IPC = 1）
```

### 1.2 分支指令的问题

```
遇到条件跳转时：
  if (x >= 128) sum += x;

流水线遇到 jge 指令后，不知道下一条指令是哪里（true 分支还是 false 分支）。
如果等待执行结果再取下一条指令，流水线就会空转（Stall）。

示例（10 阶段流水线）：

  if 条件跳转（jge 指令）
  ├── 条件为真 → 跳到 "sum += x"
  └── 条件为假 → 继续顺序执行

  不预测：等待 jge 执行完（约 5 阶段后知道结果），损失 5 个 cycle
  预测：猜测一个方向，预取对应指令，预测正确则无惩罚
```

### 1.3 分支预测失败惩罚

```
预测失败时（Branch Misprediction Penalty）：
  已经错误预取并执行的指令必须被丢弃（Pipeline Flush）
  重新从正确地址取指

惩罚（cycles）≈ 流水线深度 - 分支执行阶段位置

Intel Core（现代）：约 15~20 cycles
AMD Zen 3：约 17 cycles
ARM Cortex-A76：约 16 cycles

以 15 cycles 惩罚、3 GHz CPU 为例：
  预测失败 = 5 ns 的浪费
  在紧密循环中（如 N=100,000 次迭代）：
    全部预测失败：100,000 × 15 cycles = 1,500,000 cycles ≈ 0.5 ms
    叠加 1000 次重复（REPS）：500 ms 的纯惩罚
```

---

## 二、分支预测器的硬件实现

### 2.1 BTB（Branch Target Buffer）

```
BTB（分支目标缓冲器）：记录每条分支指令的目标地址

工作方式：
  1. 取指阶段：用 PC（程序计数器）查询 BTB
  2. BTB 命中：使用记录的目标地址预取
  3. BTB 未命中：无法预测目标（首次执行此分支）

BTB 的限制：
  容量有限（通常 4K~16K 条目）
  大型程序可能 BTB 容量不足（Thrashing）

BTB 对间接跳转（如虚函数调用）尤为重要：
  直接跳转（jmp label）：目标是常量，不需要 BTB 预测内容
  间接跳转（jmp [rax]）：目标在运行时确定，必须靠 BTB/ITTAGE 预测
```

### 2.2 BHR（Branch History Register）

```
BHR（分支历史寄存器）：记录最近 N 条分支的结果（T=跳/N=不跳）

例：BHR = [T, N, T, T, N, T, N, N, ...]（最近 8 条分支）

用途：利用历史模式预测未来
  "过去 4 次都是 T,T,T,T → 下次也可能是 T"

局部历史（Local BHR）：每条分支指令有自己的历史寄存器
全局历史（GHR）：所有分支共享同一历史寄存器
```

### 2.3 PHT（Pattern History Table）

```
PHT（模式历史表）：将 BHR 历史映射到预测结果

实现：2位饱和计数器数组
  状态机：
  ┌──────────────────────────────────────────────────────────┐
  │ 00 (强不跳) → 01 (弱不跳) → 10 (弱跳) → 11 (强跳)      │
  │   ←预测不跳─────────────────────────────────────→预测跳 │
  └──────────────────────────────────────────────────────────┘
  遇到 T（跳转）：计数器 +1（最大 11）
  遇到 N（不跳）：计数器 -1（最小 00）

  2位计数器的优势：单次反转不会立即改变预测
  → 稳定的连续模式（全 T 或全 N）不受偶尔异常干扰
```

### 2.4 TAGE（Tagged Geometric Length History）

现代处理器使用更先进的 TAGE 预测器：

```
TAGE 特点：
  多个预测表，使用不同长度的历史（几何级数：1, 2, 4, 8, 16, 32 ...）
  Tag 匹配确认预测有效性（减少冲突）

TAGE 准确率：
  简单模式（始终 T 或 N）：接近 100%
  周期性模式（如 TTTN）：接近 100%
  相关模式（前一条分支影响本分支）：~95%
  随机 50/50 分支：~50%（无法突破理论极限）
```

---

## 三、静态预测 vs 动态预测

### 3.1 静态预测（编译器提示）

```cpp
// 向编译器提示分支概率，影响代码布局（热路径连续）
void process(int x) {
    if (__builtin_expect(x > 0, 1)) {  // 提示：大概率 x > 0
        handle_positive(x);            // 热路径：连续内存，利于 I-Cache
    } else {
        handle_negative(x);            // 冷路径：可能在远处
    }
}

// 汇编影响：
// 热路径代码紧跟 jcc 指令（减少跳转，利于预取）
// 冷路径代码放在函数末尾（减少 I-Cache 污染）
```

### 3.2 动态预测的局限性

```
动态预测无法突破的情况：

1. 真随机数据（50/50 分支）：
   if (random_bit) ...  → 预测准确率 ~50%，接近随机猜测

2. 稀疏的特殊情况：
   if (rarely_true_condition) ...  → 预测器会学会"始终预测不跳"
   但偶尔为真时必然 miss（无法避免）

3. 大量不同分支竞争 PHT 槽（Aliasing）：
   循环内大量 if-else → PHT 条目被不同分支"污染"

4. 间接跳转（vtable 调用）：
   call [vtable[idx]] → 目标地址依赖数据，难以预测
```

---

## 四、数据依赖的分支：排序后为何更快

### 4.1 问题设定

```cpp
// branch_bench.cpp 第 18-23 行
long sum_branch(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        if (x >= 128) sum += x;  // 分支条件：x >= 128
    return sum;
}

// arr 中的值是 0~255 的均匀分布整数
// 50% 的值 >= 128（条件成立），50% < 128（条件不成立）
```

### 4.2 排序数组 vs 未排序数组

```
未排序数组（随机顺序）：
  值：73, 200, 15, 128, 45, 255, 89, 134, ...
  分支：N,  T,   N,   T,  N,   T,  N,    T, ...
  预测器看到 NTNTNTN... 随机序列 → 准确率 ~50%

排序后数组（升序）：
  值：0, 1, 2, ..., 127, 128, 129, ..., 255
  分支：N,N,N,...,N,    T,  T,  T,...,  T
  预测器学习规律：
    - 前 50% 循环：始终 N，预测器快速进入 "强不跳" 状态
    - 分界点处（127→128）：1次 miss
    - 后 50% 循环：始终 T，预测器快速进入 "强跳" 状态
  总 miss 次数：约 1次（分界点处）vs N/2 次（随机时）
```

```mermaid
graph LR
    subgraph "未排序：随机 T/N 序列"
        U1["N"] --> U2["T"] --> U3["N"] --> U4["T"] --> U5["N"]
        U1 --- UM["预测器无法学习\n每次猜错率 ~50%"]
    end
    subgraph "排序：连续 N 然后连续 T"
        S1["N"] --> S2["N"] --> S3["N"] --> S4["T"] --> S5["T"]
        S3 --- SM["分界点 1 次 miss\n其余全部命中"]
        style S4 fill:#ff9999
    end
```

---

## 五、代码深度解析

### 5.1 三种 sum 实现

```cpp
// branch_bench.cpp 第 18-43 行

// 版本 1：有分支（条件跳转）
long sum_branch(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        if (x >= 128) sum += x;
    // 汇编：cmp + jl .skip + add + .skip:
    // 依赖预测器猜测是否跳过 add
    return sum;
}

// 版本 2：无分支（乘法）
long sum_branchless(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        sum += x * (x >= 128);  // (x >= 128) 是 0 或 1
    // 汇编：cmp + setge ecx（将比较结果存入 0/1）+ imul + add
    // 无跳转指令，预测器无需参与
    return sum;
}

// 版本 3：三元运算符（通常生成 cmov）
long sum_ternary(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        sum += (x >= 128) ? x : 0;
    // 编译器通常生成 cmov（条件移动指令）：
    // xor ecx, ecx
    // cmp eax, 128
    // cmovge ecx, eax    ← 无分支！
    // add sum, ecx
    return sum;
}
```

### 5.2 关键汇编对比

```asm
; sum_branch 的内层循环（-O2，有分支）
.loop_branch:
    mov  eax, [rsi + rcx*4]   ; x = arr[i]
    cmp  eax, 128
    jl   .skip                 ; ← 条件跳转！预测器参与
    add  rdx, rax              ; sum += x
.skip:
    inc  rcx
    cmp  rcx, rdi
    jl   .loop_branch

; sum_branchless 的内层循环（-O2，无分支）
.loop_branchless:
    mov  eax, [rsi + rcx*4]   ; x = arr[i]
    xor  ebx, ebx
    cmp  eax, 128
    setge bl                   ; bl = (x >= 128) ? 1 : 0（无跳转！）
    imul eax, ebx              ; x = x * (0 or 1)
    add  rdx, rax              ; sum += x
    inc  rcx
    cmp  rcx, rdi
    jl   .loop_branchless

; sum_ternary（编译器可能生成 cmov）
.loop_ternary:
    mov  eax, [rsi + rcx*4]   ; x = arr[i]
    xor  ebx, ebx
    cmp  eax, 128
    cmovge ebx, eax            ; ebx = (x>=128) ? x : 0（无跳转！）
    add  rdx, rbx
    inc  rcx
    cmp  rcx, rdi
    jl   .loop_ternary
```

### 5.3 bench_ms 与正确性验证

```cpp
// branch_bench.cpp 第 45-58 行
template<typename F>
double bench_ms(F func, const std::vector<int>& arr) {
    volatile long dummy = func(arr);  // warm-up（预热分支预测器）
    (void)dummy;

    auto t0 = Clock::now();
    long result = 0;
    for (int r = 0; r < REPS; r++)    // REPS = 1000
        result += func(arr);
    auto t1 = Clock::now();
    if (result == 0xDEAD) std::cout << result;  // 防 DCE
    return ms(t1-t0).count();
}
```

注意：warm-up 调用对分支预测器有影响——它会让预测器预先"学习"数组的分支模式。对于有序数组，warm-up 后预测器已经进入稳定状态，测量更准确。

---

## 六、无分支编程技巧

### 6.1 条件移动（CMOV）

```cpp
// 用 cmov 代替 if-else（编译器通常可以自动识别这种模式）

// 模式1：三元运算符
int a = (condition) ? x : y;   // 编译器倾向生成 cmov

// 模式2：min/max（cmov 的典型应用）
int m = (a < b) ? a : b;       // cmovge 或 cmovl
// std::min 通常也生成 cmov

// 模式3：abs（无分支绝对值）
// 有分支：
int abs_val = (x < 0) ? -x : x;
// 无分支（利用算术右移）：
int mask = x >> 31;            // 负数全 1，非负数全 0
int abs_val = (x ^ mask) - mask;  // 相当于 x >= 0 ? x : -x

// 或者简单地用：
int abs_val = std::abs(x);     // 编译器通常生成无分支代码
```

### 6.2 布尔乘法（Boolean Multiplication）

```cpp
// 将条件转换为 0/1，再乘以数据（避免条件跳转）

// 有分支：
if (condition) result += value;

// 无分支（乘以 0 或 1）：
result += value * (int)condition;
// 注意：这会额外执行乘法，比 cmov 多一条指令
//       但完全消除了分支预测依赖

// 更高效的写法（利用 cmov）：
long contribution = condition ? value : 0;
result += contribution;
```

### 6.3 位操作避免分支

```cpp
// 不引入分支的位操作技巧

// 判断是否为 2 的幂：
bool is_power_of_two(int n) {
    return n > 0 && (n & (n - 1)) == 0;  // 无分支
}

// 向上取整到 2 的幂：
int next_power_of_two(int n) {
    n--;
    n |= n >> 1;
    n |= n >> 2;
    n |= n >> 4;
    n |= n >> 8;
    n |= n >> 16;
    return n + 1;  // 全无分支
}

// 条件赋值（不用 if）：
int clamp(int val, int lo, int hi) {
    // 有分支版本：3次比较 + 可能3次跳转
    // 无分支：使用 std::min/max（编译器生成 cmov）
    return std::max(lo, std::min(val, hi));
}
```

### 6.4 数据结构设计减少分支

```cpp
// 策略：用数据结构的属性代替条件判断

// 有分支：
for (auto& item : items) {
    if (item.type == TYPE_A) processA(item);
    else if (item.type == TYPE_B) processB(item);
    else processDefault(item);
}

// 无分支（函数指针 / vtable）：
using ProcessFunc = void(*)(Item&);
ProcessFunc handlers[NUM_TYPES] = {processA, processB, processDefault};
for (auto& item : items) {
    handlers[item.type](item);  // 替换分支为间接跳转
}
// 注意：间接跳转也有预测成本（BTB），但通常优于随机分支
```

---

## 七、`__builtin_expect` 的使用

### 7.1 基本语法

```cpp
// __builtin_expect(expr, expected_value)
// 告诉编译器：expr 的值很可能等于 expected_value

// 常见用法：
if (__builtin_expect(x != 0, 1)) {  // 预期 x != 0 为 true（常见情况）
    ...
}

if (__builtin_expect(error_code != 0, 0)) {  // 预期没有错误（罕见情况）
    handle_error();
}

// 宏定义（Linux 内核风格）：
#define likely(x)   __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

if (unlikely(ptr == nullptr)) {
    return -EINVAL;
}
if (likely(fast_path_condition)) {
    fast_path();
}
```

### 7.2 对代码布局的影响

```cpp
void process(Request* req) {
    if (unlikely(req == nullptr)) {  // 罕见情况
        log_error();
        return;
    }
    // 正常处理...
    handle(req);
}
```

```asm
; __builtin_expect 影响代码布局：

; 无提示时，编译器可能把 null 检查的处理放在主流程中：
test   rdi, rdi
jne    .normal_path      ; 跳到正常路径
call   log_error
ret
.normal_path:
call   handle
ret

; 使用 unlikely 后：
test   rdi, rdi
je     .cold_path         ; 极少发生，跳到冷路径（前向预测偏好不跳）
call   handle
ret

.cold_path:
call   log_error
ret
; I-Cache 效率更高：正常路径代码连续，无需跳过冷代码
```

### 7.3 `[[likely]]` 和 `[[unlikely]]`（C++20）

```cpp
// C++20 标准属性（不依赖 GCC 扩展）
if (condition) [[likely]] {
    common_case();
} else [[unlikely]] {
    rare_case();
}

// 在 switch 中：
switch (value) {
    [[likely]] case 0:
        common_handler();
        break;
    [[unlikely]] case 255:
        error_handler();
        break;
}
```

---

## 八、循环退出的预测误差

### 8.1 循环退出分支的特殊性

```cpp
// 循环中有两个分支：循环体内的分支 + 循环退出条件
for (int i = 0; i < N; i++) {
    if (arr[i] >= 128) sum += arr[i];  // ← 内层分支（随机/有序）
}
// ↑ 循环继续条件 i < N：
//   N-1 次为真（继续），1 次为假（退出）
//   预测器会学习 "几乎总是继续"
//   最后一次（i == N）预测失败：1 次 miss（可接受）
```

### 8.2 小循环的预测特性

```cpp
// 短循环（N < 8）：预测器可能学习整个循环模式
for (int i = 0; i < 4; i++) {
    process(arr[i]);
}
// 模式：TTT(N)（3次继续，1次退出）
// 预测器可能记住此模式，几乎 0 miss

// 超短循环：考虑展开
int sum = arr[0] + arr[1] + arr[2] + arr[3];  // 无循环分支
```

### 8.3 带哨兵的循环（Sentinel Loop）

```cpp
// 技巧：在数组末尾放一个不满足条件的值，消除长度检查

// 原始（双条件）：
char* find_zero(char* p, int len) {
    for (int i = 0; i < len; i++)
        if (p[i] == 0) return p + i;
    return nullptr;
}

// 哨兵法（单条件，减少一半分支）：
char* find_zero_sentinel(char* p, int maxlen) {
    p[maxlen] = 0;  // 设置哨兵（需要 maxlen+1 空间！）
    while (*p != 0) p++;
    return p;  // 如果在 maxlen 处停止，说明未找到
}
```

---

## 九、间接跳转预测：虚函数的代价

### 9.1 虚函数调用的汇编

```cpp
class Base { public: virtual void process() = 0; };
class DerivedA : public Base { void process() override { ... } };
class DerivedB : public Base { void process() override { ... } };

Base* obj = ...;
obj->process();   // 间接调用

// 汇编等价：
// mov rax, [obj]          ; 加载 vptr（虚函数表指针）
// call [rax + offset]     ; 间接调用 vtable[0]（process 的槽位）
//
// 这是间接跳转，目标地址在运行时才知道
// 依赖 BTB（分支目标缓冲器）预测
```

### 9.2 多态调用的预测准确率

```
场景1：单一类型（总是 DerivedA）
  → BTB 学习到固定目标地址
  → 预测准确率 ~100%
  → 性能接近非虚函数

场景2：两种类型交替（DerivedA, DerivedB, DerivedA, ...）
  → BTB 可学习到 2状态模式（如果 TAGE 历史足够）
  → 准确率可能 ~75-90%

场景3：随机多种类型
  → BTB 无法预测目标
  → 每次调用都有 BTB miss 惩罚（~15-20 cycles）
  → 相当于每次 L3 cache miss！

结论：虚函数在多态场景下的真实代价 = 间接跳转惩罚 + 额外内存加载（vptr, vtable）
```

### 9.3 减少虚函数调用的技术

```cpp
// 技术1：去虚化（Devirtualization）
// 如果编译器能确定运行时类型，会内联虚函数
// 条件：final 类或静态已知类型
class Concrete final : public Base {
    void process() override final { ... }
};
Concrete* c = new Concrete();
c->process();  // 编译器知道类型是 Concrete → 直接调用，无间接跳转

// 技术2：批量处理同类型对象（减少预测失败）
// 差：随机混合类型
for (Base* obj : mixed_objects) obj->process();

// 好：按类型分组处理
for (DerivedA* a : a_objects) a->process();  // 同类型 → BTB 稳定
for (DerivedB* b : b_objects) b->process();

// 技术3：std::variant + std::visit（静态分发）
using Variant = std::variant<DerivedA, DerivedB>;
std::visit([](auto& obj) { obj.process(); }, variant_obj);
// 编译器可能生成条件跳转（更可预测的直接分支）
```

---

## 十、编译与运行实验

### 10.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase06_branch_prediction -j$(nproc)
```

直接编译：

```bash
g++ -O2 -march=native -std=c++17 \
    phase06_branch_prediction/branch_bench.cpp \
    -o branch_bench
```

### 10.2 运行与预期输出

```bash
./branch_bench
```

预期输出（N=100,000，REPS=1000）：

```
=== Branch Prediction Benchmark ===
  N=100000, REPS=1000

Sorted   array (branch):      120.3 ms
Unsorted array (branch):      578.4 ms
Unsorted array (branchless):  148.7 ms
Unsorted array (ternary):     145.2 ms

Branch misprediction penalty: 4.8x slowdown
Branchless speedup over unsorted-branch: 3.9x
```

### 10.3 查看生成的汇编

```bash
# 查看三个函数的汇编
g++ -O2 -march=native -S -masm=intel \
    phase06_branch_prediction/branch_bench.cpp \
    -o branch_bench.s

# 查找 sum_branch 的汇编（应有 jl/jge 等条件跳转）
grep -A 20 "_Z11sum_branch" branch_bench.s | head -30

# 查找 sum_branchless 的汇编（应有 setge/imul 而无 jcc）
grep -A 20 "_Z14sum_branchless" branch_bench.s | head -30

# 查找 sum_ternary（应有 cmovge 而无 jcc）
grep -A 20 "_Z11sum_ternary" branch_bench.s | head -30

# 确认 branchless/ternary 版本无 jl/jg/jle/jge 等条件跳转：
grep "j[lg][el]\?" branch_bench.s
```

---

## 十一、perf 分析分支预测

### 11.1 分支统计

```bash
# 测量分支预测失败率
perf stat -e branches,branch-misses ./branch_bench

# 示例输出：

# === 未排序数组（有分支版本）===
# 10,000,000,000  branches
#  5,001,234,567  branch-misses    # 50% miss 率！（随机 50/50 数据）
#                                   # 与理论分析完全吻合

# === 排序数组（有分支版本）===
# 10,000,000,000  branches
#         23,456  branch-misses    # 接近 0% miss 率！
#                                   # 分界点处的极少 miss

# === 无分支版本（任何数组）===
# 10,000,000,000  branches         # 主要是循环分支
#        156,789  branch-misses    # 只有循环退出 miss（100K次 × 1000 reps）
```

### 11.2 精确测量分支 miss

```bash
# 更精确的分支统计（x86 具体事件）
perf stat -e \
  cpu/event=0xC5,umask=0x00/,\  # BR_MISP_RETIRED.ALL_BRANCHES
  cpu/event=0xC4,umask=0x00/   \ # BR_INST_RETIRED.ALL_BRANCHES
  ./branch_bench

# 或使用符号名（更通用）
perf stat -e branch-misses:u,branches:u ./branch_bench
# :u 表示只计数用户空间的事件
```

### 11.3 perf record + 热点分析

```bash
# 记录分支 miss 的热点位置
perf record -e branch-misses:u -g ./branch_bench
perf report --stdio

# 输出会显示哪行代码贡献了最多的分支 miss
# 未排序版本应该在 sum_branch 的 if 行显示高比例
```

---

## 十二、何时用分支，何时用无分支

### 12.1 决策标准

```
使用有分支的情况：
1. 分支高度可预测（接近 100% 或接近 0%）
   例：错误处理、空指针检查、循环退出
2. 分支体很重（包含大量计算或函数调用）
   用无分支时，两路都执行，浪费更多
3. 数据已知有序或有规律
   预测器能学会规律，miss 率极低

使用无分支的情况：
1. 分支难以预测（数据随机，50/50）
2. 分支体极轻（1~2 条指令）
3. SIMD 向量化时（SIMD 需要无分支计算掩码）
4. 性能关键的热循环，数据来自用户输入

不确定时：
  → 测量！用 perf 检查 branch-misses 比率
  → branch-misses > 5% → 考虑无分支
  → branch-misses < 1% → 保留分支（预测器表现好）
```

### 12.2 权衡表

| 情况 | 推荐 | 理由 |
|------|------|------|
| 分支 miss 率 > 10% | 无分支 | miss 代价 > 额外指令代价 |
| 分支 miss 率 < 1% | 保留分支 | 预测器工作良好 |
| 分支体 > 10 指令 | 保留分支 | 无分支执行两路代价大 |
| SIMD 计算 | 无分支（mask） | SIMD 必须无分支 |
| 随机输入数据 | 无分支 | 数据无规律，预测器必然失败 |
| 已排序数据 | 保留分支 | 排序后预测器表现完美 |

---

## 十三、总结

### 13.1 分支预测核心规律

```
规律 1：规律性 > 随机性
  有规律的分支（总是 T，总是 N，TNTNTN...）预测器能学习
  随机分支（真随机 50/50）无法被预测，代价固定

规律 2：排序数据让分支可预测
  随机数组 if (x>=128) → 50% miss
  排序数组 if (x>=128) → ~0 miss（除分界点外）

规律 3：无分支消除预测依赖，但引入额外计算
  cmov/setge：额外 1~2 指令，但彻底消除 miss 惩罚
  值得当且仅当 miss 概率 × miss 惩罚 > 额外指令代价

规律 4：间接跳转比直接分支更难预测
  虚函数调用：BTB miss = L3 miss 级别的惩罚
  热点虚函数 → 考虑去虚化（final, 类型分组）

规律 5：用 perf 数据驱动决策
  不要猜测，测量 branch-misses 比率
```

### 13.2 分支优化检查清单

```
□ 性能关键的循环中有 if 分支？
□ 用 perf stat -e branch-misses 检查 miss 率？
□ Miss 率 > 5%？考虑无分支版本
□ 数据能否排序？排序后预测器表现提升
□ 热路径中有 unlikely 条件？用 __builtin_expect 标注
□ 虚函数调用热点？考虑去虚化或类型分组
□ 修改后重新测量，确认改善
```

---

*上一章：[Phase 05 — 内存对齐与 Padding](../phase05_alignment/README.md)*
*下一章：[Phase 07 — 软件预取](../phase07_prefetch/README.md)*
