# Phase 03 — 模板实例化与代码膨胀

## 目录

1. [模板的本质：编译期代码生成](#1-模板的本质编译期代码生成)
2. [代码膨胀的量化](#2-代码膨胀的量化)
3. [函数模板 vs 类模板的实例化时机](#3-函数模板-vs-类模板的实例化时机)
4. [模板特化 vs 偏特化](#4-模板特化-vs-偏特化)
5. [SFINAE 原理](#5-sfinae-原理)
6. [constexpr vs 模板元编程](#6-constexpr-vs-模板元编程)
7. [用 void* 技巧减少代码膨胀](#7-用-void-技巧减少代码膨胀)
8. [模板递归展开的编译期栈](#8-模板递归展开的编译期栈)
9. [实验：Stack 模板的代码膨胀](#9-实验stack-模板的代码膨胀)
10. [编译时间代价](#10-编译时间代价)
11. [总结与最佳实践](#11-总结与最佳实践)

---

## 1. 模板的本质：编译期代码生成

C++ 模板是一套**编译期代码生成**机制。当你写 `template<typename T> class Stack`，你并没有在写一个类——你在写一个**生成类的蓝图（blueprint）**。每次用不同类型实例化模板，编译器就会生成一份**全新的代码**。

```mermaid
flowchart LR
    T["template<typename T>\nclass Stack { ... }"]
    T -->|"Stack<int>"| SI["Stack<int> 的机器码\npush/pop/top/size..."]
    T -->|"Stack<double>"| SD["Stack<double> 的机器码\npush/pop/top/size..."]
    T -->|"Stack<string>"| SS["Stack<string> 的机器码\npush/pop/top/size..."]
    SI --> BIN["可执行文件\n（三份独立的机器码）"]
    SD --> BIN
    SS --> BIN
```

这与 Java/C# 的泛型**根本不同**：
- Java 泛型：类型擦除，运行时只有一份 `ArrayList` 实现（用 `Object`），需要装箱/拆箱
- C++ 模板：每种类型生成独立机器码，无类型擦除，但代码体积增大

### 模板的两阶段编译

```
阶段 1（模板定义时）:
  - 检查基本语法
  - 不检查依赖于 T 的表达式的合法性

阶段 2（模板实例化时，T 被替换为具体类型）:
  - 生成实际代码
  - 检查所有表达式的合法性
  - 此时才会报错（如 T 不支持某操作符）
```

---

## 2. 代码膨胀的量化

### 理论分析

对于本实验中的 `Stack<T>` 模板，它有 5 个成员函数：

```cpp
template<typename T>
class Stack {
    std::vector<T> data_;
public:
    void push(const T& v);  // 5 个成员函数
    void pop();
    const T& top() const;
    bool empty() const;
    size_t size() const;
};
```

实例化 3 种类型后：

| 实例化类型 | 生成的函数 | 说明 |
|-----------|-----------|------|
| `Stack<int>` | push/pop/top/empty/size（int 版本）| 使用 `vector<int>` |
| `Stack<double>` | push/pop/top/empty/size（double 版本）| 使用 `vector<double>` |
| `Stack<string>` | push/pop/top/empty/size（string 版本）| 使用 `vector<string>` |

总计：**15 份函数实现**（如果不被内联/合并的话）。

### 实际测量方法

```bash
# 编译（不内联）
g++ -O0 -c phase03_template/test.cpp -o /tmp/phase03.o

# 查看所有 Stack 相关符号
nm -C /tmp/phase03.o | grep "Stack<"

# 典型输出：
# 0000... T Stack<int>::push(int const&)
# 0000... T Stack<int>::pop()
# 0000... T Stack<int>::top() const
# 0000... T Stack<double>::push(double const&)
# 0000... T Stack<double>::pop()
# ... 共 15 个符号

# 查看 .text 段大小
size /tmp/phase03.o
# text    data    bss    dec    hex    filename
# 2048     128      0   2176    880    phase03.o
# （与只用一种类型相比）
```

### 代码膨胀的实际影响

| 场景 | .text 段大小变化 | 影响 |
|------|----------------|------|
| 1 种类型 | 基准 | — |
| 3 种类型（如本实验） | ~3x | 中等影响 |
| 10 种类型 | ~10x | 显著影响 |
| 嵌入式系统（Flash 有限）| 可能超出 Flash 容量 | 严重影响 |
| 服务器程序（代码缓存） | 可能降低 I-Cache 命中率 | 中等影响 |

### 为什么有时代码不会膨胀

**内联优化**：当模板函数很短，编译器可能将所有实例都内联到调用点，符号表中根本不出现 `Stack<int>::push` 等符号。

```bash
# -O2 下再测试：
g++ -O2 -c phase03_template/test.cpp -o /tmp/phase03_opt.o
nm -C /tmp/phase03_opt.o | grep "Stack<"
# 可能输出很少的符号（大部分被内联了）
size /tmp/phase03_opt.o
# 可能更小（内联后 Stack 的函数消失了）
```

---

## 3. 函数模板 vs 类模板的实例化时机

### 类模板：按需实例化成员函数

类模板的成员函数只有在**被实际调用**时才会实例化（Lazy Instantiation）：

```cpp
template<typename T>
class MyClass {
public:
    void method_a() { /* 使用 T */ }
    void method_b() { T::non_existent_static_func(); }  // 有错误！
};

MyClass<int> obj;
obj.method_a();  // OK，method_a<int> 被实例化
// obj.method_b(); 如果不调用，method_b<int> 不会被实例化，不报错！
```

### 函数模板：在调用点立即实例化

```cpp
template<typename T>
void func(T x) { /* 使用 T */ }

func(42);      // 立即实例化 func<int>
func(3.14);    // 立即实例化 func<double>
func("hello"); // 立即实例化 func<const char*>
```

### 显式实例化 vs 隐式实例化

```cpp
// 隐式实例化（最常见）：在使用时自动生成
Stack<int> s;  // 编译器自动实例化 Stack<int>

// 显式实例化声明（extern template）：告诉编译器不要在本 TU 实例化
// 在 stack.h 中声明 extern template class Stack<int>;
// 在 stack_instantiation.cpp 中显式实例化
template class Stack<int>;  // 只在这一个 TU 中生成机器码

// 优点：减少重复实例化，加快编译速度，减小目标文件大小
```

---

## 4. 模板特化 vs 偏特化

### 全特化（Full Specialization）

```cpp
// 主模板
template<typename T>
class Stack {
    std::vector<T> data_;
    // ...通用实现
};

// 全特化：针对 bool 类型的特殊实现（位压缩存储）
template<>
class Stack<bool> {
    std::vector<uint8_t> data_;  // 每个 bool 只用 1 位
    size_t size_ = 0;
public:
    void push(bool v) { /* 位操作实现 */ }
    // ...
};
```

### 偏特化（Partial Specialization）

偏特化只能用于**类模板**（函数模板不能偏特化，用重载代替）：

```cpp
// 主模板
template<typename T, typename Allocator = std::allocator<T>>
class MyVector { /* 通用实现 */ };

// 偏特化：针对指针类型（类型擦除 trick）
template<typename T, typename Allocator>
class MyVector<T*, Allocator> {
    // 用 void* 实现底层存储，减少代码膨胀
    std::vector<void*> data_;
public:
    void push_back(T* p) { data_.push_back(p); }
    T* operator[](size_t i) { return static_cast<T*>(data_[i]); }
};
```

### 特化的优先级规则

```
实例化优先级（从高到低）:
1. 全特化（完全匹配）
2. 偏特化（更具体的匹配）
3. 主模板（最通用的匹配）

例: MyVector<int*> 的匹配:
  - 全特化 MyVector<int*>: 如果有，优先用
  - 偏特化 MyVector<T*>: 次之
  - 主模板 MyVector<T>: 最后
```

### 函数模板的重载（代替偏特化）

```cpp
// 函数模板不能偏特化，用重载代替
template<typename T>
void process(T x) { printf("generic\n"); }

// 不能：template<typename T> void process<T*>(T* x) {}  // 编译错误

// 正确：用重载
template<typename T>
void process(T* x) { printf("pointer version\n"); }

// 调用时，重载决议会选择更具体的版本
int x = 42;
process(x);    // 调用 process<int>
process(&x);   // 调用 process<int*>（更具体）
```

---

## 5. SFINAE 原理

SFINAE = **S**ubstitution **F**ailure **I**s **N**ot **A**n **E**rror

当模板参数替换失败时，编译器不报错，而是简单地将该候选从重载集中移除。

### 基本示例

```cpp
// 只有当 T 有 size() 方法时才可调用
template<typename T>
auto get_size(const T& container)
    -> decltype(container.size(), size_t{}) {
    return container.size();
}

// 对于没有 size() 的类型，上面的模板不参与重载（SFINAE 失败）
// 可以提供一个备选版本：
template<typename T>
size_t get_size(const T& x) {
    return 1;  // 默认返回 1
}

std::vector<int> v;
int n = 42;
get_size(v);  // 调用第一个（vector 有 size()）
get_size(n);  // 调用第二个（int 没有 size()，第一个 SFINAE 失败）
```

### `std::enable_if` 实现 SFINAE

```cpp
// 只对整型有效
template<typename T>
typename std::enable_if<std::is_integral<T>::value, T>::type
double_value(T x) {
    return x * 2;
}

// C++14 简化写法
template<typename T>
std::enable_if_t<std::is_integral_v<T>, T>
double_value_14(T x) {
    return x * 2;
}

// C++20 Concepts（更清晰）
template<std::integral T>
T double_value_20(T x) {
    return x * 2;
}
```

### SFINAE 的实现原理

```
SFINAE 发生在模板参数替换阶段（substitution phase）：
1. 编译器尝试将具体类型替换到模板参数
2. 如果替换导致非法类型或表达式（在"立即上下文"中）
3. 不报错，只是从候选集移除该模板
4. 继续尝试其他候选

"立即上下文"(immediate context) 的范围:
  - 函数签名（返回类型、参数类型、函数体外的 decltype）
  - 不包括函数体内部！
```

```cpp
template<typename T>
auto bad_sfinae(T x) {
    typename T::value_type v;  // 函数体内，不是 SFINAE，会报错
    return v;
}

template<typename T>
auto good_sfinae(T x) -> typename T::value_type {  // 返回类型，是 SFINAE
    return x.front();
}
```

---

## 6. constexpr vs 模板元编程

### 传统模板元编程（TMP）

C++98/03 时代，编译期计算只能通过模板递归实现：

```cpp
// Fibonacci via template metaprogramming
template<int N>
struct Fib {
    static const int value = Fib<N-1>::value + Fib<N-2>::value;
};

template<> struct Fib<0> { static const int value = 0; };
template<> struct Fib<1> { static const int value = 1; };

// 编译期计算
int f10 = Fib<10>::value;  // 编译期确定为 55，运行时是常量

// 问题：
// 1. 语法晦涩，难以调试
// 2. 每次实例化都生成一个新的类型，增加编译时间
// 3. 递归深度有限制（通常 900 层）
```

### constexpr 函数（C++11/14/17）

```cpp
// 同样是编译期计算，语法清晰
constexpr int fib(int n) {
    if (n <= 1) return n;
    return fib(n-1) + fib(n-2);
}

constexpr int f10 = fib(10);  // 编译期计算
int runtime_n = 10;
int f_runtime = fib(runtime_n);  // 也可以运行时调用！

// 优势：
// 1. 语法与普通函数相同
// 2. 可以在运行时调用（当参数不是编译期常量时）
// 3. 调试更容易
// 4. 不生成额外的类型实例
```

### 对比：模板 TMP vs constexpr

| 特性 | 模板 TMP | constexpr |
|------|---------|-----------|
| C++ 版本 | C++98 | C++11（基础），C++14/17（增强） |
| 语法可读性 | 晦涩 | 清晰 |
| 调试难度 | 非常难 | 较容易（可运行时调用）|
| 编译速度 | 慢（大量类型实例化） | 快 |
| 运行时调用 | 不可能 | 可以 |
| 适用场景 | 类型计算、类型选择 | 值计算 |
| 递归限制 | ~900 层（`-ftemplate-depth`） | 更高（`-fconstexpr-depth`）|

### 类型计算仍需要模板

```cpp
// 这类类型级计算还是需要模板：

// 选择合适的整型
template<int Bits>
struct Int;
template<> struct Int<8>  { using type = int8_t;  };
template<> struct Int<16> { using type = int16_t; };
template<> struct Int<32> { using type = int32_t; };
template<> struct Int<64> { using type = int64_t; };

// 使用
typename Int<32>::type x;  // x 是 int32_t 类型
```

---

## 7. 用 void* 技巧减少代码膨胀

### 问题：指针模板的膨胀

```cpp
template<typename T>
class Stack {
    std::vector<T> data_;
    // ...
};

// Stack<int*>, Stack<float*>, Stack<MyClass*> 都会生成独立代码
// 但操作指针的逻辑完全相同！只是类型不同
```

### 解决方案：类型擦除（void* 技巧）

```cpp
// 底层实现：只处理 void*（一份代码）
class StackBase {
protected:
    std::vector<void*> data_;
public:
    void push_base(void* p) { data_.push_back(p); }
    void pop_base()         { data_.pop_back(); }
    void* top_base() const  { return data_.back(); }
    bool empty() const      { return data_.empty(); }
    size_t size() const     { return data_.size(); }
};

// 类型安全的包装（thin wrapper，通常被内联，不生成机器码）
template<typename T>
class Stack : private StackBase {
public:
    void push(T* p)      { push_base(p); }          // inline
    void pop()           { pop_base(); }              // inline
    T* top() const       { return static_cast<T*>(top_base()); }  // inline
    using StackBase::empty;
    using StackBase::size;
};

// 现在 Stack<int*>, Stack<float*> 共用同一份 StackBase 机器码
// 只有类型转换是 inline 的（零代码生成）
```

### 标准库的使用

早期的 `std::vector<bool>` 就是一种特殊实现（位压缩），Qt 的容器类（`QList`、`QVector`）使用了类似的 void* 技巧。

```cpp
// C++ 标准库也用了类似技巧：
// std::vector<bool> 是 vector 的特化，用位压缩存储
// std::function 用类型擦除处理不同的 callable

// boost::any / std::any 完全基于类型擦除
std::any a = 42;
std::any b = std::string("hello");
// 运行时多态，但无需继承层次
```

### 代码膨胀减少的量化

| 实现方式 | N 种指针类型的实例 | 生成的机器码量 |
|---------|-----------------|--------------|
| 直接模板 | N | O(N × 函数大小) |
| void* 技巧 | N | O(1 × 函数大小 + N × 薄包装) |
| 薄包装通常内联 | N | ≈ O(1 × 函数大小) |

---

## 8. 模板递归展开的编译期栈

### 递归展开的原理

模板递归是在**编译时**展开的——每一层递归都实例化一个新的类或函数，形成一个编译期"调用栈"：

```cpp
// 编译期递归：计算幂次
template<int Base, int Exp>
struct Power {
    static const int value = Base * Power<Base, Exp-1>::value;
    // 实例化链: Power<2,10> → Power<2,9> → ... → Power<2,0>
};

template<int Base>
struct Power<Base, 0> {
    static const int value = 1;  // 递归终止
};

// Power<2,10>::value = 1024（编译期计算）
```

### 递归展开可视化

```mermaid
graph TD
    P10["Power<2,10>\nvalue = 2 * Power<2,9>::value"]
    P9["Power<2,9>\nvalue = 2 * Power<2,8>::value"]
    P2["Power<2,2>\nvalue = 2 * Power<2,1>::value"]
    P1["Power<2,1>\nvalue = 2 * Power<2,0>::value"]
    P0["Power<2,0>\nvalue = 1（特化）"]
    P10 --> P9
    P9 --> |"..."| P2
    P2 --> P1
    P1 --> P0
```

每个节点都是一个**独立的类型实例化**，编译器要实例化 11 个类（`Power<2,0>` 到 `Power<2,10>`）。

### 递归深度限制

```bash
# 默认递归深度限制（GCC）
g++ -ftemplate-depth=1024  # 默认是 900

# 超出限制的错误信息：
# error: template instantiation depth exceeds maximum of 900
```

### 打包展开（C++11 Variadic Templates）

可变参数模板结合编译期展开，常见于 `std::tuple`、`std::variant` 的实现：

```cpp
// 编译期遍历类型列表
template<typename... Ts>
struct TypeList {};

// 递归展开
template<typename Head, typename... Tail>
void print_types() {
    printf("%s\n", typeid(Head).name());
    if constexpr (sizeof...(Tail) > 0)
        print_types<Tail...>();
}

print_types<int, double, std::string>();
// 编译期生成三个特化版本
```

---

## 9. 实验：Stack 模板的代码膨胀

### 测试代码分析

```cpp
// 三种类型的 Stack 实例
TEST(Template, IntStack)    { Stack<int> s; ... }
TEST(Template, DoubleStack) { Stack<double> s; ... }
TEST(Template, StringStack) { Stack<std::string> s; ... }
```

每种类型触发的实例化：

| 类型 | 触发实例化 | 底层容器 |
|------|----------|---------|
| `Stack<int>` | `Stack<int>::push/pop/top/empty/size` | `std::vector<int>` |
| `Stack<double>` | `Stack<double>::push/pop/top/empty/size` | `std::vector<double>` |
| `Stack<std::string>` | `Stack<std::string>::push/pop/top/empty/size` | `std::vector<std::string>` |

### 验证命令

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
make phase03_test

# 查看所有实例化的符号
nm -C phase03_test | grep "Stack<" | grep -v " U "
# 预期输出包含:
# Stack<int>::push(int const&)
# Stack<int>::pop()
# Stack<double>::push(double const&)
# Stack<std::__cxx11::basic_string<...>>::push(...)
# ...

# 统计数量
nm -C phase03_test | grep "Stack<" | grep -v " U " | wc -l

# 查看代码段大小
size phase03_test
```

### `CodeBloat` 测试的启示

```cpp
TEST(Template, CodeBloat) {
    // 解决方案注释：用 vector<void*> 底层实现
    // 这正是类型擦除的思想
    SUCCEED();
}
```

测试中的注释揭示了解决方案：用 `void*` 底层统一实现，外层提供类型安全的薄包装。

---

## 10. 编译时间代价

### 模板对编译速度的影响

模板是 C++ 编译慢的主要原因之一：

```
普通头文件:
  #include <stdio.h> → 预处理后 ~1000 行代码

模板头文件:
  #include <iostream> → 预处理后 ~60000 行代码（含所有模板）
  #include <algorithm> → 大量模板实例化
```

### 减少编译时间的技巧

**技巧 1：显式实例化声明（extern template）**

```cpp
// stack.h（头文件）
template<typename T> class Stack { ... };
extern template class Stack<int>;     // 声明：不在本 TU 实例化
extern template class Stack<double>;

// stack.cpp（源文件）
template class Stack<int>;    // 只在这里实例化一次
template class Stack<double>;

// 效果：所有包含 stack.h 的 TU 不再各自实例化 Stack<int>
// 链接时用 stack.cpp 提供的单一实例
```

**技巧 2：将模板实现放到 .cpp 文件（显式实例化）**

```cpp
// stack.h
template<typename T>
class Stack {
    void push(const T& v);  // 只有声明
    // ...
};

// stack.cpp
#include "stack.h"
template<typename T> void Stack<T>::push(const T& v) { ... }

// 显式实例化
template class Stack<int>;
template class Stack<double>;
// 只支持这两种类型，其他类型无法使用（链接错误）
```

**技巧 3：使用预编译头（PCH）**

```bash
g++ -x c++-header heavy_template.h -o heavy_template.h.gch
g++ main.cpp -include heavy_template.h  # 使用预编译头
```

---

## 11. 总结与最佳实践

### 模板代码膨胀的代价总结

```mermaid
graph TD
    A[模板实例化] --> B[代码体积增大]
    A --> C[编译时间增加]
    A --> D[运行时好处]
    B --> B1[可执行文件更大]
    B --> B2[I-Cache 压力增大]
    C --> C1[每个 TU 独立实例化]
    C --> C2[模板头文件展开大]
    D --> D1[无运行时类型擦除开销]
    D --> D2[内联优化更充分]
    D --> D3[零抽象开销]
```

### 何时用模板，何时用虚函数

| 场景 | 推荐 | 原因 |
|------|------|------|
| 类型在编译期已知 | 模板 | 零运行时开销，可内联 |
| 类型在运行时才知道 | 虚函数 | 必须用运行时多态 |
| 性能关键路径 | 模板 | 避免虚函数的3次间接寻址 |
| 二进制接口稳定性 | 虚函数 | ABI 更稳定 |
| 代码体积受限（嵌入式）| 虚函数 或 void* 技巧 | 避免模板膨胀 |
| 算法库（STL 风格）| 模板 | 通用性 + 零开销 |

### 减少代码膨胀的最佳实践

1. **将非类型相关的逻辑提取到非模板基类**（void* 技巧）
2. **使用 extern template 避免重复实例化**
3. **对于指针类型统一用 void* 底层**（因为所有指针大小相同）
4. **constexpr 代替模板元编程**（现代 C++，更清晰，更快编译）
5. **合理使用模板**：不要为了"通用性"而过度模板化

### 检查清单

- [ ] 是否有多种类型的模板实例，且逻辑完全相同？考虑类型擦除
- [ ] 是否在多个 TU 重复实例化同样的模板？考虑 extern template
- [ ] 是否有模板头文件拖慢了整个项目的编译？考虑 PCH
- [ ] 编译期计算是否可以用 constexpr 代替 TMP？
- [ ] 是否有超深的模板递归？设置合理的终止条件

---

## 附录：编译验证命令

```bash
# 查看所有模板实例化的符号
nm -C phase03_test | grep "Stack" | sort

# 比较有/无模板的二进制大小
g++ -O2 test.cpp -o test_with_template
# 统计 .text 段大小
size test_with_template

# 查看预处理后的行数（感受模板头文件的展开量）
g++ -E test.cpp | wc -l

# 查看编译时间
time g++ -O2 test.cpp -o test

# 使用 Bloaty 工具分析代码膨胀（如果安装了）
# bloaty phase03_test -- -d compileunits,symbols
```
