# Phase 04 — 异常机制与零开销原则

## 目录

1. [C++ 异常的设计哲学](#1-c-异常的设计哲学)
2. [两种异常实现方式](#2-两种异常实现方式)
3. [零开销异常的实现：基于表的展开](#3-零开销异常的实现基于表的展开)
4. [EH 数据段详解](#4-eh-数据段详解)
5. [异常展开（Unwinding）的详细步骤](#5-异常展开unwinding的详细步骤)
6. [noexcept 的优化效果](#6-noexcept-的优化效果)
7. [异常与析构函数](#7-异常与析构函数)
8. [性能测量实验](#8-性能测量实验)
9. [常见陷阱](#9-常见陷阱)
10. [总结：何时使用异常](#10-总结何时使用异常)

---

## 1. C++ 异常的设计哲学

C++ 异常的核心设计目标是**零开销原则**（Zero-Cost Exception Handling）：

> 如果你不使用异常，你不应该为异常机制付出任何代价。

这个目标意味着：
- **正常路径（不抛异常）**：与没有异常机制的代码**完全相同**的性能
- **异常路径（实际抛出异常）**：性能较差，但这被认为是可以接受的（异常是"异常情况"）

对比 C 语言的错误码方式：
```c
// C 风格：每次调用都有检查代价
int result = func(a, b, &err);
if (err != 0) handle_error(err);    // 即使成功也要执行 if 检查
result = func2(result, c, &err);
if (err != 0) handle_error(err);    // 再次检查
```

```cpp
// C++ 异常风格：正常路径零开销
try {
    int result = func(a, b);        // 无条件分支，零开销
    result = func2(result, c);      // 无条件分支，零开销
} catch (const Error& e) {
    handle_error(e);                // 只有抛出时才有代价
}
```

---

## 2. 两种异常实现方式

### 方式一：setjmp/longjmp（历史方案，有运行时开销）

```c
#include <setjmp.h>

jmp_buf buf;

void may_fail() {
    longjmp(buf, 1);  // "抛出"异常，跳回 setjmp 处
}

void caller() {
    if (setjmp(buf) == 0) {
        // 正常路径
        may_fail();
    } else {
        // 异常处理
    }
}
```

`setjmp` 的开销：
- 每次调用 `setjmp` 需要**保存整个寄存器集合**（~200 字节数据）
- 即使不发生异常，每个 `setjmp` 都有固定开销
- **不支持析构函数**（不是 C++ 风格的 RAII）

### 方式二：基于表的展开（Table-Based Unwinding，现代方案）

```
正常路径上：零额外指令（零开销！）
异常表只在数据段中存在，不影响正常执行流

当 throw 发生时：
  运行时库读取异常表 → 找到 catch 块 → 展开栈帧 → 调用析构
```

这是现代 GCC/Clang 的默认实现（Itanium C++ ABI）。

### 对比

| 特性 | setjmp/longjmp | 基于表的展开 |
|------|----------------|------------|
| 正常路径开销 | 有（保存寄存器）| 零 |
| 异常路径开销 | 较小 | 较大（查表 + 展开）|
| 支持析构函数 | 否 | 是（RAII）|
| 代码大小 | 小（无额外数据段）| 大（需要异常表）|
| 适用场景 | C 语言 | C++（标准方式）|

---

## 3. 零开销异常的实现：基于表的展开

### 核心思想

编译器在**编译期**分析每个函数的每条指令，记录：
- "如果在这个指令处发生异常，应该跳到哪个 catch 块"
- "在展开到这里时，需要调用哪些析构函数"

这些信息存放在**异常处理表（Exception Handling Table）**中，是**只读数据**，不影响正常执行路径上的任何指令。

### 正常路径的汇编对比

```cpp
// 版本1：错误码
int divide_errcode(int a, int b, int* err) {
    if (b == 0) { if (err) *err = -1; return 0; }
    if (err) *err = 0;
    return a / b;
}

// 版本2：异常
int divide_exception(int a, int b) {
    if (b == 0) throw std::runtime_error("division by zero");
    return a / b;
}
```

`divide_exception` 的汇编（正常路径，`b != 0`）：

```nasm
divide_exception(int, int):
    test   esi, esi          ; 检查 b == 0
    je     .throw_path       ; 只有 b==0 时才走异常路径
    ; === 正常路径（与错误码版本几乎相同）===
    mov    eax, edi
    cdq
    idiv   esi
    ret

.throw_path:
    ; ... 调用 __cxa_throw，启动展开机制
    ; 这段代码在正常执行时从不运行
```

**关键**：正常路径（`b != 0`）的汇编与错误码版本几乎完全相同——只有一个 `test + je`（而错误码版本也有同样的检查）。

---

## 4. EH 数据段详解

### 相关的 ELF 段

```bash
# 查看含异常信息的段
readelf -S phase04_test | grep -E "eh_frame|gcc_except"

# 输出类似:
# [14] .eh_frame_hdr  PROGBITS   ...  (帧索引，用于快速查找)
# [15] .eh_frame      PROGBITS   ...  (栈展开信息：CFI，DWARF)
# [22] .gcc_except_table PROGBITS ...  (LSDA：catch 块位置，清理操作)
```

### .eh_frame 段（Call Frame Information）

`.eh_frame` 包含 DWARF CFI（Call Frame Information），描述了如何从每个函数的任意指令处恢复调用者的状态（用于栈展开）：

```
CFI 记录的格式（简化）:
  CIE (Common Information Entry):
    - 返回地址寄存器
    - 栈帧的默认对齐方式
    - augmentation string（"zR"等）

  FDE (Frame Description Entry):
    - 对应的函数地址范围
    - 如何重建 sp, rbp, rip（每条指令处的不同规则）
```

### .gcc_except_table 段（LSDA）

LSDA = **Language-Specific Data Area**（语言特定数据区域）

每个含有 `try/catch` 的函数都有一个 LSDA 记录，包含：

```
LSDA 结构:
  call_site_table:
    - landing_pad: catch 块的地址
    - action_record: 如果异常匹配，执行什么动作
    - [start, end): 受保护的代码范围

  action_table:
    - type_filter: 捕获的异常类型（typeinfo 指针）
    - cleanup_flag: 是否需要调用析构函数

  type_table:
    - 所有 catch 语句捕获的类型的 typeinfo 指针
```

### noexcept 对数据段的影响

```bash
# 有异常的函数：有 .gcc_except_table 条目
int divide_exception(int a, int b) {
    if (b == 0) throw std::runtime_error("...");
    return a / b;
}

# noexcept 函数：NO .gcc_except_table 条目
int divide_noexcept(int a, int b) noexcept {
    return a / b;
}
```

`noexcept` 函数不需要 LSDA，因为它承诺不会抛出异常——编译器无需为它生成异常处理表。

---

## 5. 异常展开（Unwinding）的详细步骤

### throw 的完整执行流程

```mermaid
flowchart TD
    A["throw std::runtime_error('msg')"] --> B["1. 分配异常对象\n__cxa_allocate_exception(sizeof(runtime_error))"]
    B --> C["2. 构造异常对象\nnew(storage) runtime_error('msg')"]
    C --> D["3. 调用 __cxa_throw\n传入: 异常对象地址, typeinfo, 析构函数指针"]
    D --> E["4. _Unwind_RaiseException\n开始栈展开过程"]
    E --> F["5. 阶段一：搜索阶段\n从当前帧向上遍历调用栈\n调用每个函数的 personality routine\n寻找可以处理该异常的 catch 块"]
    F --> G{找到处理者?}
    G -- 否 --> H["std::terminate()"]
    G -- 是 --> I["6. 阶段二：清理阶段\n再次从当前帧向上遍历\n执行每个帧中的 cleanup（调用析构函数）\n直到找到的 catch 块"]
    I --> J["7. 跳转到 landing pad\n（catch 块）执行"]
    J --> K["8. 正常执行 catch 体\n最后 __cxa_end_catch"]
```

### Personality Routine

每个帧都有一个 "personality routine"（人格例程，gcc_personality_v0），它负责：
1. 检查当前帧是否有匹配的 catch
2. 如果有：返回 `_URC_HANDLER_FOUND`
3. 如果没有但有清理工作（析构函数）：返回 `_URC_INSTALL_CONTEXT` 执行清理
4. 如果没有：返回 `_URC_CONTINUE_UNWIND` 继续往上找

### Landing Pad（着陆垫）

landing pad 是编译器生成的代码块，位于 catch 块的起始处。它负责：

```cpp
// 编译器生成的 landing pad（伪代码）
landing_pad:
    // 获取当前异常对象
    exception = __cxa_begin_catch(exceptionObject);

    // 执行 catch 体
    user_catch_body();

    // 清理异常对象
    __cxa_end_catch();
```

### 异常路径的实际代价

一次完整的 throw/catch 涉及：

| 步骤 | 代价 |
|------|------|
| `__cxa_allocate_exception` | 堆分配（~malloc）|
| 异常对象构造 | 取决于异常类型 |
| `_Unwind_RaiseException` | 函数调用 |
| 阶段一：遍历调用栈 | O(栈深度) × personality routine 调用 |
| 阶段二：清理 | O(需要析构的对象数) × 析构函数调用 |
| 跳转到 landing pad | 控制流转移 |
| `__cxa_end_catch` + 释放 | 堆释放 |

**典型代价：数微秒到数十微秒**，比错误码慢 1000-10000 倍。

---

## 6. noexcept 的优化效果

### noexcept 的承诺

```cpp
int divide_noexcept(int a, int b) noexcept {
    return a / b;  // 承诺：这个函数不会抛出异常
}
```

如果 `noexcept` 函数内部发生了异常（例如调用了会抛异常的函数），C++ 标准规定：**立即调用 `std::terminate()`**，程序终止，不展开栈。

### noexcept 带来的编译器优化

**优化 1：省略异常处理表**

```bash
# 查看 noexcept 函数是否有 .gcc_except_table 条目
objdump -s -j .gcc_except_table phase04_test
# divide_noexcept 不会出现在表中
```

**优化 2：移动构造函数与 noexcept**

```cpp
std::vector<std::string> v;
v.push_back("hello");
// vector 扩容时，如果 string 的移动构造是 noexcept，vector 用移动
// 如果不是 noexcept，vector 必须用拷贝（因为移动失败无法回滚）

class MyString {
    // 没有 noexcept 的移动构造
    MyString(MyString&&) { ... }
};

class MyStringGood {
    // 有 noexcept 的移动构造（更优）
    MyStringGood(MyStringGood&&) noexcept { ... }
};
```

**优化 3：尾调用优化（TCO）**

noexcept 函数更容易做尾调用优化，因为不需要保留帧来支持展开。

**优化 4：std::move_if_noexcept**

```cpp
// std::vector 扩容时使用的逻辑
template<typename T>
void vector_reallocate(T* src, T* dst, size_t n) {
    for (size_t i = 0; i < n; i++) {
        // 如果 T 的移动构造是 noexcept，使用移动；否则使用拷贝
        new(dst + i) T(std::move_if_noexcept(src[i]));
    }
}
```

### noexcept 的正确使用原则

```cpp
// 应该标 noexcept 的情况：
// 1. 析构函数（析构函数默认是 noexcept 的）
~Resource() noexcept { delete[] data; }

// 2. 移动构造和移动赋值（几乎总是 noexcept）
Resource(Resource&&) noexcept { ... }
Resource& operator=(Resource&&) noexcept { ... }

// 3. swap 函数
void swap(Resource& other) noexcept {
    std::swap(data, other.data);
}

// 4. 纯粹的算术操作
int add(int a, int b) noexcept { return a + b; }

// 不应该随意标 noexcept 的情况：
// - 函数内部调用了可能抛异常的函数
// - 函数体逻辑复杂，未来可能添加异常
// 错误标记 noexcept 会导致程序在异常时 terminate() 而不是被 catch
```

---

## 7. 异常与析构函数

### RAII 与异常安全

C++ 异常机制的强大之处在于：**展开时会自动调用栈上所有对象的析构函数**。

```cpp
void f() {
    File file("data.txt");     // 构造：打开文件
    Database db("localhost");  // 构造：连接数据库

    process(file, db);         // 可能抛异常

    // 如果 process() 抛异常：
    // 1. db 的析构函数被调用（关闭数据库连接）
    // 2. file 的析构函数被调用（关闭文件）
    // 资源自动释放！
}
```

### 析构函数中不应抛出异常

如果析构函数抛出异常，而当前已经有一个异常正在被处理（展开过程中），则 `std::terminate()` 被调用：

```cpp
struct BadResource {
    ~BadResource() {
        throw std::runtime_error("cleanup failed");  // 危险！
    }
};

void f() {
    BadResource r;
    throw std::runtime_error("original error");  // 开始展开
    // 展开到 r 时，~BadResource() 再次抛异常
    // std::terminate() 被调用！两个异常不能同时传播
}
```

**规则：析构函数必须是 noexcept 的（C++11 默认如此）。**

### 异常安全的级别

```
强异常安全（Strong Exception Safety）:
  操作要么完全成功，要么完全没有效果
  "commit or rollback"语义

基本异常安全（Basic Exception Safety）:
  如果抛出异常，程序处于有效（但可能不同）状态
  没有资源泄漏，所有析构函数正确运行

无异常安全（No Exception Safety）:
  异常导致程序状态损坏、资源泄漏（应避免）
```

实现强异常安全的常用技术：

```cpp
// Copy-and-Swap Idiom（实现强异常安全的赋值运算符）
MyClass& operator=(MyClass other) {  // 参数按值传递（拷贝或移动）
    swap(*this, other);              // 绝不抛异常的 swap
    return *this;
    // other 的析构函数清理旧数据
}
// 如果拷贝构造抛异常：*this 未被修改（强异常安全）
```

---

## 8. 性能测量实验

### 测试设计

本模块的两个性能测试：

#### `NormalPathBench`：正常路径对比

```cpp
// 1000万次调用，正常路径（b=3，不为0）
for (int i = 0; i < BENCH_N; i++)
    sum += divide_errcode(i, 3, &err);   // 错误码版本

for (int i = 0; i < BENCH_N; i++) {
    try { sum += divide_exception(i, 3); }  // 异常版本
    catch (...) {}
}
```

预期结果（典型输出）：
```
Normal path: errcode=0.50 ns, exception=0.52 ns
```

两者**几乎相同**，印证了零开销原则：正常路径上，异常机制不增加任何开销。

#### `ThrowPathBench`：异常路径对比

```cpp
// 1000次调用，异常路径（b=0，触发抛出/异常）
for (int i = 0; i < 1000; i++)
    sum += divide_errcode(i, 0, &err);   // 错误码：只有一次 if

for (int i = 0; i < 1000; i++) {
    try { sum += divide_exception(i, 0); }
    catch (const std::runtime_error&) { sum++; }
}
```

预期结果（典型输出）：
```
Exception path: errcode=0.01 us, throw/catch=10.5 us
Throw is ~1000x slower than errcode
```

**异常路径比错误码慢约 1000 倍**（具体数字取决于硬件和栈深度）。

### 为什么异常路径那么慢

1. **堆分配**：`__cxa_allocate_exception` 调用 `malloc`（~100ns）
2. **字符串构造**：`std::runtime_error` 的消息字符串需要分配内存
3. **两次栈遍历**：搜索阶段 + 清理阶段，各需要 O(栈深度) 的 CFI 查找
4. **CFI 查找**：查找 `.eh_frame` 表需要二分查找
5. **personality routine 调用**：每个帧调用一次
6. **堆释放**：`free` 在最后

### 基准数据参考

| 操作 | 典型代价（现代 x86-64）|
|------|---------------------|
| 普通函数调用 | ~1 ns |
| 虚函数调用 | ~2-5 ns |
| 错误码检查（不触发错误）| ~0.5 ns（一个 branch）|
| 零开销异常（不触发）| ~0.5 ns（相同）|
| `throw`/`catch`（简单情况）| ~5-20 µs |
| `throw`/`catch`（深栈）| ~50-100 µs |

---

## 9. 常见陷阱

### 陷阱一：在析构函数中抛出异常

```cpp
// 危险：析构函数抛异常
struct ResourceBad {
    ~ResourceBad() {
        if (!committed_) throw std::logic_error("not committed");
    }
};

// 正确：析构函数不抛异常，但可以记录错误或断言
struct ResourceGood {
    ~ResourceGood() noexcept {
        if (!committed_) {
            fprintf(stderr, "ERROR: Resource not committed!\n");
            // 不抛异常！
        }
    }
};
```

### 陷阱二：过度使用异常

```cpp
// 不推荐：用异常控制正常流程
int find_index(const std::vector<int>& v, int x) {
    for (size_t i = 0; i < v.size(); i++)
        if (v[i] == x) return i;
    throw std::invalid_argument("not found");  // 每次"未找到"都抛异常
}

// 推荐：用返回值表示"未找到"
std::optional<size_t> find_index(const std::vector<int>& v, int x) {
    for (size_t i = 0; i < v.size(); i++)
        if (v[i] == x) return i;
    return std::nullopt;  // 清晰，零开销
}
```

### 陷阱三：用 catch(...) 吞掉所有异常

```cpp
// 危险：吞掉所有异常，掩盖真正的错误
try {
    do_important_work();
} catch (...) {
    // 什么都不做
}

// 正确：至少记录日志
try {
    do_important_work();
} catch (const std::exception& e) {
    log_error(e.what());
    // 然后决定是否重新抛出
    throw;  // 或者不抛，让上层处理
}
```

### 陷阱四：异常规格说明（已废弃）

```cpp
// C++03 时代的异常规格说明（C++11 废弃，C++17 移除）
void f() throw(std::runtime_error);  // 声明只抛这个类型

// 这样的声明有严重问题：
// 1. 如果抛出了其他类型，调用 std::unexpected()（通常终止）
// 2. 编译器不会优化（不像 noexcept）
// 3. 运行时检查代价
```

---

## 10. 总结：何时使用异常

### 适合使用异常的场景

```mermaid
flowchart TD
    E["发生了某种错误"] --> Q1{错误是否\n真的是"异常"情况?}
    Q1 -- 是 --> Q2{调用方能否\n合理地忽略错误?}
    Q2 -- 否 --> Q3{错误码是否\n难以传播/难以忽略?}
    Q3 -- 是 --> USE_EX["使用异常\n（构造函数失败、深层错误传播）"]
    Q1 -- 否 --> USE_EC["使用错误码/optional\n（普通的'未找到'等情况）"]
    Q2 -- 是 --> USE_EC
    Q3 -- 否 --> USE_EC
```

### 异常 vs 错误码的选择指南

| 场景 | 建议 |
|------|------|
| 构造函数失败（无法通过返回值报错）| 异常 |
| 深层嵌套调用，错误需要跨越多层传播 | 异常 |
| 调用方几乎不可能忽略错误（逻辑错误）| 异常 |
| 频繁发生的"预期"错误（如：文件不存在）| 错误码/optional |
| 性能关键路径，错误频率较高 | 错误码/expected |
| 嵌入式系统（禁用异常 `-fno-exceptions`）| 错误码 |
| C 接口兼容 | 错误码 |

### 五条黄金规则

1. **析构函数必须是 noexcept**（C++11 默认如此，不要违反）
2. **移动操作应该标 noexcept**（让 vector 等容器能够优化）
3. **不要用异常控制正常流程**（异常是给"真正异常"的情况的）
4. **noexcept 要言而有信**（不能在 noexcept 函数里调用可能抛异常的函数而不处理）
5. **正常路径零开销是真实的**——不要因为"担心异常开销"而在正常路径上用错误码

---

## 附录：相关命令

```bash
# 查看异常处理相关的段大小
readelf -S phase04_test | grep -E "eh_frame|except_table|rodata"

# 查看 .gcc_except_table 内容（LSDA）
objdump -s -j .gcc_except_table phase04_test

# 比较有/无 noexcept 的 .eh_frame 大小
g++ -O2 -c test_no_noexcept.cpp -o a.o
g++ -O2 -c test_noexcept.cpp    -o b.o
readelf -S a.o | grep eh_frame  # 更大
readelf -S b.o | grep eh_frame  # 更小

# 禁用异常（嵌入式等场景）
g++ -fno-exceptions test.cpp
# 此时 throw/catch 不可用，但代码段更小，.eh_frame 消失

# 查看 __cxa_throw 等符号（确认异常机制在用）
nm -C phase04_test | grep cxa
```
