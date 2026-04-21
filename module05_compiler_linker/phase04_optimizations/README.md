# Phase 04 — 编译器优化

## 一、优化的层次

编译器优化按作用范围分为三级：

```mermaid
graph TD
    A["编译器优化"] --> B["局部优化\n(Local Optimization)\n基本块内"]
    A --> C["全局优化\n(Global Optimization)\n函数内跨基本块"]
    A --> D["过程间优化\n(IPO/LTO)\n跨函数/跨编译单元"]

    B --> B1["常量折叠\n代数化简\n强度削减"]
    C --> C1["死代码消除\n公共子表达式消除\n循环优化"]
    D --> D1["内联展开\n别名分析\n全程序优化"]
```

---

## 二、常量折叠（Constant Folding）

### 定义

编译期计算常量表达式，将其替换为结果值。

### 代码示例（opt_demo.cpp L9-11）

```cpp
int constant_folding() {
    return 2 * 3 + 4;  // 编译器直接计算 = 10
}
```

### 汇编对比

```asm
; -O0（无优化）：
constant_folding():
    push rbp
    mov  rbp, rsp
    mov  eax, 10      ; 编译器已经折叠了！（即使 O0 也做）
    pop  rbp
    ret

; -O2：
constant_folding():
    mov  eax, 10      ; 直接返回立即数
    ret
```

### 常量折叠的扩展

```cpp
// 常量传播（Constant Propagation）：
int x = 5;
int y = x * 2;   // → y = 10（x 是常量，传播其值）
int z = y + 3;   // → z = 13

// 编译期枚举/constexpr：
constexpr int SIZE = 1024 * 1024;
char buf[SIZE];   // SIZE 在编译期计算

// 折叠范围：
// 加减乘除、位运算、比较、类型转换
// sizeof、alignof（完全编译期）
// 模板元编程（TMP）的所有计算
```

---

## 三、死代码消除（Dead Code Elimination，DCE）

### 定义

删除永远不会被执行，或其结果永远不被使用的代码。

### 代码示例（opt_demo.cpp L14-19）

```cpp
int dead_code_elimination(int x) {
    if (false) {
        return -1;  // 永远不执行 → 删除
    }
    return x + 1;
}
```

### 汇编对比

```asm
; -O0：
dead_code_elimination(int):
    ; if(false) 的检查和整个 if 块都存在
    cmp  eax, 0          ; 检查 false（编译器已知是0）
    jne  .else
    mov  eax, -1         ; dead code
    jmp  .end
.else:
    lea  eax, [rdi+1]
.end:
    ret

; -O1+：
dead_code_elimination(int):
    lea  eax, [rdi+1]    ; 直接计算 x+1，dead code 完全消失
    ret
```

### DCE 的触发条件

```cpp
// 1. 条件永假
if (false) { /* 删除 */ }
if (0) { /* 删除 */ }

// 2. 不可达代码
return x;
int y = x + 1;  // return 之后：不可达，删除

// 3. 结果未使用（+副作用分析）
int unused = expensive_pure_fn();  // 纯函数且结果未用 → 可能删除
// 但：有副作用的函数不能删除
// printf(...); 不能删除（有输出副作用）

// 4. 整个未使用函数（LTO 下）
static void helper() { ... }  // 如果没有调用，O2+ 删除
```

---

## 四、内联（Inlining）

### 定义

将函数调用替换为函数体，消除 call/ret 开销。

### 代码示例（opt_demo.cpp L22-26）

```cpp
static inline int add_one(int x) { return x + 1; }

int uses_add_one(int x) {
    return add_one(add_one(x));  // 两次调用
}
```

### 汇编对比

```asm
; -O0（不内联）：
uses_add_one(int):
    push rbp
    mov  rbp, rsp
    call add_one    ; 第一次调用
    call add_one    ; 第二次调用（用第一次的返回值）
    pop  rbp
    ret

; -O1+（内联）：
uses_add_one(int):
    lea  eax, [rdi+2]   ; 直接计算 x+2，两次 add_one 融合！
    ret
```

### 内联的判断标准

编译器根据**代价模型（cost model）**决定是否内联：

```
内联的收益：
  - 消除 call/ret 开销（约 5-10 cycles）
  - 消除参数传递（push/pop 或寄存器设置）
  - 允许后续优化（常量折叠、DCE 等在更大作用域内）
  - 减少分支预测失败（call 是间接跳转）

内联的代价：
  - 代码膨胀（code bloat）→ I-cache 压力增大
  - 编译时间增加

GCC 的内联阈值（近似）：
  - inline 关键字：提示但不保证
  - 函数体大小 < --param max-inline-insns-single (默认300 RTL insns)
  - 调用次数多 → 更倾向于内联
  - 热路径 → 更倾向于内联（PGO）
```

### 强制内联和禁止内联

```cpp
// 强制内联（即使编译器认为不值得）
__attribute__((always_inline)) inline int fast_fn(int x) { ... }

// 禁止内联（调试/性能分析时用）
__attribute__((noinline)) int debug_fn(int x) { ... }
```

---

## 五、尾调用优化（Tail Call Optimization，TCO）

### 定义

如果函数的最后一个操作是函数调用（尾调用），可以将其转换为跳转，避免新建栈帧。

### 代码示例（opt_demo.cpp L29-32）

```cpp
int count_down(int n) {
    if (n <= 0) return 0;
    return count_down(n - 1);  // 尾递归
}
```

### 汇编对比

```asm
; -O0（递归调用，每次递归都创建新栈帧）：
count_down(int):
    test edi, edi
    jle  .return_zero
    sub  edi, 1
    call count_down     ; 新建栈帧！n=100时有100层栈
    ret
.return_zero:
    xor  eax, eax
    ret

; -O2（尾递归消除，转换为循环）：
count_down(int):
.loop:
    test edi, edi
    jle  .return_zero
    sub  edi, 1
    jmp  .loop          ; jmp 代替 call！O(1) 栈空间
.return_zero:
    xor  eax, eax
    ret
```

### TCO 的前提条件

```cpp
// 必须是尾调用（最后一个操作就是调用，且返回值直接用）
return f(n-1);          // ✓ 尾调用

// 以下不是尾调用：
return f(n-1) + 1;      // ✗ 调用后还有加法
return n * f(n-1);      // ✗ 调用后还有乘法（普通递归斐波那契）
```

---

## 六、循环展开（Loop Unrolling）

### 定义

将循环体重复展开多次，减少循环控制开销（比较/跳转/计数器更新）。

### 代码示例（opt_demo.cpp L35-40）

```cpp
int loop_unroll(const int* arr, int n) {
    int sum = 0;
    for (int i = 0; i < n; i++) sum += arr[i];
    return sum;
}
```

### 展开示意

```asm
; 原始（每次迭代1次加法 + 1次比较 + 1次跳转）：
.loop:
    add eax, [rdi + rcx*4]
    inc rcx
    cmp rcx, rdx
    jl  .loop

; 展开4次（每4次迭代只有1次比较 + 1次跳转）：
.loop4:
    add eax, [rdi + rcx*4]
    add eax, [rdi + rcx*4 + 4]
    add eax, [rdi + rcx*4 + 8]
    add eax, [rdi + rcx*4 + 12]
    add rcx, 4
    cmp rcx, rdx
    jl  .loop4
; + 尾部处理剩余元素
```

**-O3 + -march=native 下**：编译器还会自动向量化，同时展开：
```asm
; -O3 -mavx2：展开 + 向量化
.loop32:
    vpaddd ymm0, ymm0, [rdi + rcx*4]   ; 8个int一次处理
    add    rcx, 8
    cmp    rcx, rsi
    jl     .loop32
```

---

## 七、强度削减（Strength Reduction）

### 定义

将代价高的操作替换为等价但代价低的操作。

```cpp
// 乘法 → 移位 + 加法
x * 2    → x << 1          (编译器必做)
x * 8    → x << 3          (编译器必做)
x * 9    → (x << 3) + x   (编译器通常做)
x * 15   → (x << 4) - x   (编译器通常做)

// 除法 → 乘倒数（浮点）
x / 2.0  → x * 0.5         (-ffast-math 下)
x / 3.0  → x * 0.3333...  (-ffast-math 下)

// 模运算 → 位运算（2的幂）
x % 16   → x & 15          (x为非负整数时)
x % 256  → x & 0xFF

// 幂运算 → 连续乘法
pow(x, 3) → x * x * x     (整数指数时)
```

### 循环中的归纳变量

```cpp
// 原始：
for (int i = 0; i < n; i++) {
    a[i * sizeof(int)] = i;    // 每次循环都要乘法
}

// 强度削减后：
int *p = a, stride = sizeof(int);
for (int i = 0; i < n; i++, p += stride) {
    *p = i;    // 加法代替乘法
}
// 编译器通常自动做这个转换
```

---

## 八、别名分析（Alias Analysis）

### 别名对优化的影响

```cpp
// 没有别名分析：编译器必须保守，无法优化
void f(int* a, int* b) {
    *a = 1;
    *b = 2;      // 如果 a == b，则 *a 最终是 2，不是 1！
    printf("%d\n", *a);  // 必须重新 load *a（因为 *b=2 可能改变了 *a）
}

// 有别名分析（restrict 指针）：
void f(int* __restrict__ a, int* __restrict__ b) {
    *a = 1;
    *b = 2;
    printf("%d\n", *a);  // 编译器知道 a≠b → *a 仍然是 1，可以用寄存器缓存
}
```

### 别名分析类型

| 类型 | GCC 标志 | 描述 |
|------|---------|------|
| 类型别名（Type-Based AA）| `-fstrict-aliasing` | 不同类型的指针视为不别名（O2默认）|
| 基于值（Value-Range AA）| 自动 | 数值范围不重叠→不别名 |
| restrict | 用户声明 | 程序员保证不别名 |

### `-fstrict-aliasing` 的规则（严格别名规则）

```cpp
// C++ 标准：不同类型的指针不能互为别名（除了char*）
int x = 42;
float* p = (float*)&x;  // UB！违反严格别名规则
*p = 1.0f;              // 未定义行为！

// 正确做法：memcpy 或 union（C 中）
float val;
memcpy(&val, &x, sizeof(float));  // 安全

// type punning 用 union（C 允许，C++ 灰色地带）
union { int i; float f; } u;
u.i = x;
float f = u.f;  // 实践中可行，但严格来说是C++中的UB
```

---

## 九、实验：观察各种优化

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase04_optimizations

# 编译不同优化级别
g++ -O0 -masm=intel -S opt_demo.cpp -o opt_O0.s
g++ -O2 -masm=intel -S opt_demo.cpp -o opt_O2.s
g++ -O3 -masm=intel -S opt_demo.cpp -o opt_O3.s

# 常量折叠：
grep -A 3 "constant_folding" opt_O2.s
# 应看到: mov eax, 10

# 死代码消除：
grep -A 8 "dead_code" opt_O0.s   # O0: 有 jne/return -1
grep -A 3 "dead_code" opt_O2.s   # O2: 只有 lea eax,[rdi+1]

# 内联：
grep "call" opt_O0.s | grep "add_one"   # O0: 有 call
grep "call" opt_O2.s | grep "add_one"   # O2: 无 call（已内联）

# 尾递归消除：
grep -A 10 "count_down" opt_O0.s   # O0: 有 call count_down（递归调用）
grep -A 10 "count_down" opt_O2.s   # O2: 只有 jmp（循环）

# 运行
g++ -O2 opt_demo.cpp -o opt_demo && ./opt_demo
```

---

## 十、优化可视化工具

```bash
# Godbolt Compiler Explorer（推荐）
# https://godbolt.org
# 粘贴代码，选择 x86-64 gcc 10，对比 -O0/-O2/-O3

# 本地用 perf 验证优化效果
g++ -O0 -pg opt_demo.cpp -o opt_O0 && ./opt_O0
g++ -O3 -pg opt_demo.cpp -o opt_O3 && ./opt_O3
# 对比 gprof 输出（O3 下函数可能被完全内联消失）

# 用 LLVM opt 查看优化 Pass
clang -O2 -mllvm -print-after-all opt_demo.cpp 2>&1 | less
```

---

## 十一、优化 Pass 的顺序依赖

优化 Pass 必须按正确顺序执行，因为有些优化为其他优化创造机会：

```
典型优化顺序（GCC -O2）：

1. 内联（Inlining）
   → 内联后，被调用函数的常量参数变为可见

2. 常量传播（Constant Propagation）
   → 发现更多常量，产生更多死代码

3. 死代码消除（DCE）
   → 删除死代码，减小函数体

4. 循环优化（Loop Optimizations）
   → 展开/向量化/归纳变量消除

5. 代码生成（Code Generation）
   → 指令选择/寄存器分配/指令调度
```

例如，内联后才能进行某些常量折叠：
```cpp
void caller() {
    int result = square(5);   // 内联前：调用
    // 内联后：int result = 5*5; → 常量折叠 → int result = 25;
}
```
