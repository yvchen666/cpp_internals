# Phase 05 — 移动语义、RVO 与 NRVO

## 目录

1. [移动语义的动机：深拷贝的代价](#1-移动语义的动机深拷贝的代价)
2. [右值引用与值类别](#2-右值引用与值类别)
3. [std::move 的本质：只是一个 cast](#3-stdmove-的本质只是一个-cast)
4. [移动构造函数的实现](#4-移动构造函数的实现)
5. [RVO 与 NRVO（复习与深化）](#5-rvo-与-nrvo复习与深化)
6. [完美转发与 std::forward](#6-完美转发与-stdforward)
7. [返回局部变量的规则（隐式移动）](#7-返回局部变量的规则隐式移动)
8. [五法则与零法则](#8-五法则与零法则)
9. [实验结果分析](#9-实验结果分析)
10. [常见陷阱](#10-常见陷阱)
11. [总结](#11-总结)

---

## 1. 移动语义的动机：深拷贝的代价

C++11 之前，转移资源所有权只能通过**拷贝**实现，代价巨大：

```cpp
// C++03 时代：向 vector 添加一个字符串
std::vector<std::string> v;
std::string s = "hello world, this is a long string";
v.push_back(s);  // s 被深拷贝到 vector 内部！
                  // 1. 堆分配 ~34 字节
                  // 2. 内存拷贝 34 字节
                  // 3. s 还在，浪费了一份数据
```

当 `vector` 扩容时更糟糕：

```
vector<string> 扩容过程（C++03）:
  旧缓冲区: [s1][s2][s3][s4]
  新缓冲区（2倍大）:
    逐一拷贝: s1 → 堆分配 + memcpy
              s2 → 堆分配 + memcpy
              s3 → 堆分配 + memcpy
              s4 → 堆分配 + memcpy
    释放旧缓冲区，析构旧对象（释放各自的堆内存）
  总代价: 2N 次堆操作 + N 次 memcpy
```

C++11 移动语义之后：

```
vector<string> 扩容过程（C++11，移动构造 noexcept）:
  新缓冲区:
    移动 s1: 只拷贝指针 + 大小（24 字节），O(1)
    移动 s2: 同上
    ...
    将旧对象的指针置 nullptr（防止析构时 double-free）
  总代价: N 次指针拷贝（O(N) 但常数极小）
```

---

## 2. 右值引用与值类别

### C++11 的值类别（Value Categories）

C++11 将表达式分为三类：

```
              表达式
             /       \
           glvalue    rvalue
          /     \    /    \
       lvalue  xvalue    prvalue

lvalue（左值）: 有名字的、持久的对象
  - int x = 5;  // x 是左值
  - std::string s;  // s 是左值
  - 函数返回的引用: int& f();

prvalue（纯右值）: 临时的、无名字的值
  - 字面量: 42, 3.14, "hello"
  - 函数返回的非引用值: int f();
  - std::string("hello")  // 临时对象

xvalue（将亡值）: 即将被销毁的、可以"窃取"其资源的值
  - std::move(x)
  - 函数返回的右值引用: int&& f();
```

### 右值引用的语法

```cpp
int x = 42;
int& lref = x;       // 左值引用，绑定到左值
int&& rref = 42;     // 右值引用，绑定到右值（prvalue）
int&& rref2 = std::move(x);  // 右值引用，绑定到 xvalue

// 注意！rref 本身是一个左值（它有名字）
// 所以不能: int&& rref3 = rref;  // 错！rref 是左值
// 需要: int&& rref3 = std::move(rref);  // OK
```

### 函数重载与值类别

```cpp
void f(int& x)  { printf("lvalue ref\n"); }
void f(int&& x) { printf("rvalue ref\n"); }

int a = 42;
f(a);            // 调用 f(int&)：a 是左值
f(42);           // 调用 f(int&&)：42 是右值
f(std::move(a)); // 调用 f(int&&)：move(a) 产生 xvalue
```

---

## 3. std::move 的本质：只是一个 cast

`std::move` **不做任何实际的数据移动**。它只是一个类型转换，将左值转为右值引用：

### std::move 的实现

```cpp
// 标准库中 std::move 的实现（简化）
template<typename T>
constexpr std::remove_reference_t<T>&&
move(T&& t) noexcept {
    return static_cast<std::remove_reference_t<T>&&>(t);
}
```

`std::move(x)` 等价于 `static_cast<T&&>(x)`。这在汇编层面**不生成任何指令**：

```nasm
; std::move 的汇编代价（-O1 及以上）：
; 调用前: rdi = &resource
Resource r2 = std::move(r);
; 汇编:
; lea  rdi, [r2]        ; 目标地址
; lea  rsi, [r]         ; 源地址（std::move 只是把 r 作为右值引用传递）
; call Resource::Resource(Resource&&)   ; 真正的移动发生在这里！
```

`std::move` 的作用是**告诉编译器：你可以把这个对象当作临时对象对待（可以窃取其资源）**。真正的"移动"发生在**移动构造函数**或**移动赋值运算符**内部。

### 本实验的验证

```cpp
TEST(MoveRVO, StdMoveIsCast) {
    Resource r(10);
    reset();
    Resource r2 = std::move(r);  // 1. std::move：零指令；2. 移动构造：O(1) 指针拷贝
    EXPECT_EQ(g_moves, 1);       // 移动构造被调用
    EXPECT_EQ(g_copies, 0);      // 没有深拷贝
    EXPECT_EQ(r.data, nullptr);  // r 的资源被"窃取"
}
```

---

## 4. 移动构造函数的实现

### Resource 类的设计

```cpp
struct Resource {
    int* data;
    int  size;

    // 拷贝构造：O(N)，深拷贝
    Resource(const Resource& o) : data(new int[o.size]), size(o.size) {
        g_copies++;
        for (int i = 0; i < size; i++) data[i] = o.data[i];
    }

    // 移动构造：O(1)，只拷贝指针
    Resource(Resource&& o) noexcept : data(o.data), size(o.size) {
        g_moves++;
        o.data = nullptr;  // 关键：防止 o 析构时 double-free
        o.size = 0;
    }

    ~Resource() { delete[] data; }  // delete nullptr 是安全的
};
```

### 移动构造的汇编

```nasm
; Resource(Resource&& o):
; rdi = this（目标对象）
; rsi = &o（源对象，以右值引用形式传入）

Resource_move_ctor:
    ; this->data = o.data
    mov  rax, QWORD PTR [rsi]       ; rax = o.data（指针，8B）
    mov  QWORD PTR [rdi], rax       ; this->data = rax

    ; this->size = o.size
    mov  eax, DWORD PTR [rsi + 8]   ; eax = o.size（4B）
    mov  DWORD PTR [rdi + 8], eax   ; this->size = eax

    ; o.data = nullptr
    mov  QWORD PTR [rsi], 0         ; 置空，防止 double-free

    ; o.size = 0
    mov  DWORD PTR [rsi + 8], 0

    ; 计数器: g_moves++
    add  DWORD PTR [g_moves], 1

    ret
; 总计: ~6-8 条指令，完全与数据大小无关（O(1)！）
```

对比拷贝构造（N=1000）：
```nasm
; Resource(const Resource& o):
; 需要 new int[1000]（堆分配）
; 需要循环拷贝 1000 个 int（4000 字节 memcpy）
; 约 10-50 条核心指令 + 堆分配代价
```

### 移动语义的代价对比

```
Resource(size=1000) 的操作代价:

拷贝构造:
  堆分配:  ~100 ns（malloc）
  memcpy:  ~500 ns（4KB 数据）
  总计:    ~600 ns

移动构造:
  指针拷贝: ~1 ns（2 个 MOV 指令）
  总计:    ~1 ns
  提速比:  ~600x
```

---

## 5. RVO 与 NRVO（复习与深化）

### 本实验的 RVO 测试

```cpp
__attribute__((noinline))
Resource make_resource_rvo(int n) {
    Resource r(n);  // NRVO: r 直接在调用方的返回槽构造
    return r;       // NRVO: 无拷贝无移动
}

TEST(MoveRVO, RVO) {
    reset();
    Resource r = make_resource_rvo(100);
    printf("RVO: constructs=%d, copies=%d, moves=%d\n", ...);
    // 理想: constructs=1, copies=0, moves=0
    EXPECT_EQ(g_constructs, 1);
    EXPECT_EQ(g_copies, 0);
    // moves 可能是 0（完全 RVO/NRVO）或 1（编译器保守处理）
}
```

### 为什么可能 moves=0

当编译器成功做了 NRVO：
```
make_resource_rvo 的 ABI 实现:
  调用方: sub rsp, 16; mov rdi, rsp; call make_resource_rvo
  函数内: Resource r(n)
          → 编译器知道 r 就是要返回的对象
          → r 直接在 [rdi] 处构造（即调用方的 r 变量位置）
          → return r → 什么都不做
  结果: 只有一次构造，零拷贝，零移动
```

### NRVO 失败时的退路

```cpp
Resource make_resource_no_rvo(bool flag, int n) {
    Resource a(n), b(n);
    if (flag) return a;  // a 和 b 都在栈上，不知道返回哪个
    return b;            // NRVO 失败

    // 编译器的处理：
    // 1. 构造 a（在 [rsp+0]）
    // 2. 构造 b（在 [rsp+sizeof(Resource)]）
    // 3. if(flag): 调用 Resource(Resource&&)(rdi, &a)，移动 a 到返回槽
    //    else:     调用 Resource(Resource&&)(rdi, &b)，移动 b 到返回槽
    // 4. 析构 b（无论是否被选中）
    // 5. 析构 a
    // 结果: constructs=2, moves=1
}
```

### C++17 保证的 RVO 场景

```cpp
// 这些情况 C++17 强制省略（即使移动构造被删除也能编译）

// 1. 直接从函数返回临时对象
Resource make1() {
    return Resource(100);  // C++17: 强制 RVO，Resource(100) 直接在调用方构造
}

// 2. 初始化变量时
Resource r = Resource(100);  // C++17: 强制省略，等于 Resource r(100)

// 反例：NRVO 仍然不强制
Resource make2() {
    Resource r(100);
    return r;  // NRVO：允许省略，但不强制
}
```

---

## 6. 完美转发与 std::forward

### 问题：转发时值类别丢失

```cpp
// 包装函数，尝试转发参数
template<typename T>
void wrapper(T&& arg) {
    // 问题：arg 是有名字的变量，所以 arg 是左值！
    // 即使 T=int&&，arg 本身也是左值
    target(arg);  // 总是以左值方式传递，丢失右值语义
}

int x = 42;
wrapper(x);         // T=int&,  arg 是左值引用 — OK
wrapper(42);        // T=int,   arg 是右值引用，但作为左值传递 — 语义错误！
wrapper(std::move(x)); // T=int&&, 同上问题
```

### std::forward 的解决方案

```cpp
template<typename T>
void wrapper(T&& arg) {
    target(std::forward<T>(arg));
    // 如果 T=int&（左值引用）:  forward 返回 int&（保持左值）
    // 如果 T=int（非引用）:     forward 返回 int&&（恢复右值）
    // 如果 T=int&&（右值引用）: forward 返回 int&&（保持右值）
}
```

### std::forward 的实现

```cpp
// forward 的实现（来自标准库）
template<typename T>
constexpr T&&
forward(std::remove_reference_t<T>& t) noexcept {
    return static_cast<T&&>(t);
}

template<typename T>
constexpr T&&
forward(std::remove_reference_t<T>&& t) noexcept {
    static_assert(!std::is_lvalue_reference<T>::value, "bad forward");
    return static_cast<T&&>(t);
}
```

与 `std::move` 一样，`std::forward` 在汇编层面**不生成任何指令**（只是类型转换）。

### 完美转发的使用场景

```cpp
// emplace_back：完美转发参数到构造函数
template<typename... Args>
void emplace_back(Args&&... args) {
    new(end_) T(std::forward<Args>(args)...);
}

// 使用：
v.emplace_back(10);           // T(10)：直接在 vector 内存上构造
v.emplace_back("hello");      // T("hello")：转发字符串字面量
v.emplace_back(std::move(r)); // T(std::move(r))：移动构造
```

### 本实验的 emplace_back 测试

```cpp
TEST(MoveRVO, VectorPushBack) {
    std::vector<Resource> v;
    v.reserve(2);

    reset();
    v.emplace_back(10);          // 完美转发 10 到 Resource(int n)
    EXPECT_EQ(g_constructs, 1);  // 直接在 vector 内部构造
    EXPECT_EQ(g_copies, 0);      // 无拷贝
    EXPECT_EQ(g_moves, 0);       // 无移动
}
```

`emplace_back(10)` vs `push_back(Resource(10))`：

| 操作 | 构造次数 | 移动次数 | 代价 |
|------|---------|---------|------|
| `emplace_back(10)` | 1（原地构造）| 0 | 最优 |
| `push_back(Resource(10))` | 1（临时对象）| 1（移动进 vector）| 次优 |
| `push_back(r)`（r 是左值）| 0 | 0 | 1次拷贝 |

---

## 7. 返回局部变量的规则（隐式移动）

C++11/14 引入了一条重要规则：**当函数 return 一个局部变量时，如果 NRVO 不能应用，编译器会优先尝试移动构造（而不是拷贝构造）**。

```cpp
Resource make() {
    Resource r(100);
    return r;  // 1. 首先尝试 NRVO（省略）
               // 2. NRVO 不适用时，自动 std::move(r)
               // 3. 若无移动构造，才使用拷贝构造
}
```

**C++23 进一步加强**：隐式移动的条件更宽松，包括 return 参数等场景。

### 不要画蛇添足

```cpp
// 错误：显式 std::move 阻止 NRVO
Resource make_wrong() {
    Resource r(100);
    return std::move(r);  // NRVO 被阻止，强制调用移动构造
    // 无论如何都比 NRVO 慢（虽然比拷贝快）
}

// 正确：信任编译器
Resource make_right() {
    Resource r(100);
    return r;  // 编译器自动做 NRVO 或隐式移动
}
```

---

## 8. 五法则与零法则

### 三法则（Rule of Three，C++98/03）

如果一个类需要自定义以下任一操作，通常三个都需要自定义：
1. 析构函数
2. 拷贝构造函数
3. 拷贝赋值运算符

### 五法则（Rule of Five，C++11）

C++11 增加了移动语义，三法则扩展为五法则：
1. 析构函数
2. 拷贝构造函数
3. 拷贝赋值运算符
4. 移动构造函数
5. 移动赋值运算符

```cpp
class Resource {
    int* data;
    int  size;
public:
    // 1. 构造
    Resource(int n) : data(new int[n]), size(n) {}

    // 2. 析构
    ~Resource() { delete[] data; }

    // 3. 拷贝构造
    Resource(const Resource& o) : data(new int[o.size]), size(o.size) {
        std::copy(o.data, o.data + size, data);
    }

    // 4. 拷贝赋值
    Resource& operator=(const Resource& o) {
        if (this != &o) {
            delete[] data;
            data = new int[o.size];
            size = o.size;
            std::copy(o.data, o.data + size, data);
        }
        return *this;
    }

    // 5. 移动构造
    Resource(Resource&& o) noexcept
        : data(std::exchange(o.data, nullptr))
        , size(std::exchange(o.size, 0)) {}

    // 6. 移动赋值
    Resource& operator=(Resource&& o) noexcept {
        if (this != &o) {
            delete[] data;
            data = std::exchange(o.data, nullptr);
            size = std::exchange(o.size, 0);
        }
        return *this;
    }
};
```

### 零法则（Rule of Zero，现代 C++）

最好的做法是**根本不写这五个函数**——通过组合使用遵守五法则的标准库类型（`std::vector`、`std::unique_ptr`、`std::string` 等）来自动获得正确的行为：

```cpp
// 零法则：不写任何特殊成员函数
class Document {
    std::string title_;          // string 自动处理拷贝/移动
    std::vector<int> data_;      // vector 自动处理拷贝/移动
    std::unique_ptr<Config> cfg_; // unique_ptr 禁止拷贝，允许移动

    // 编译器生成的五个函数全部正确！
    // 析构：自动调用 title_, data_, cfg_ 的析构
    // 拷贝：自动调用它们的拷贝构造（但 unique_ptr 使其被删除）
    // 移动：自动调用它们的移动构造
};
```

### 特殊成员函数的自动生成规则

```
默认构造函数:
  只有在没有任何用户定义的构造函数时才自动生成

析构函数:
  总是自动生成（用户可以声明）

拷贝构造:
  用户未声明析构/拷贝赋值/移动操作时自动生成

拷贝赋值:
  用户未声明析构/拷贝构造/移动操作时自动生成

移动构造:
  用户未声明析构/拷贝操作/移动赋值时自动生成

移动赋值:
  用户未声明析构/拷贝操作/移动构造时自动生成

重要规则:
  - 声明了析构函数 → 移动操作不会自动生成（需要手动 = default）
  - 声明了任一移动操作 → 拷贝操作变为 deleted
```

---

## 9. 实验结果分析

### MoveVsCopy 测试

```cpp
TEST(MoveRVO, MoveVsCopy) {
    Resource original(1000);  // 1000 个 int

    reset();
    Resource copied = original;   // 深拷贝：4000B memcpy + 堆分配
    EXPECT_EQ(g_copies, 1);

    reset();
    Resource moved = std::move(original);  // 移动：只拷贝指针，O(1)
    EXPECT_EQ(g_moves, 1);
    EXPECT_EQ(g_copies, 0);
    EXPECT_EQ(original.data, nullptr);  // original 的资源已被转移
}
```

实际代价对比（Resource(1000)）：

| 操作 | 堆分配 | 数据复制 | 指令数 | 典型时间 |
|------|--------|---------|-------|---------|
| 拷贝构造 | 1次 new[] | 4000B | ~100 | ~500 ns |
| 移动构造 | 0 | 0（只拷贝指针）| ~6 | ~1 ns |
| **加速比** | — | — | — | **~500x** |

### RVO 测试

```
典型输出:
  RVO: constructs=1, copies=0, moves=0

解读:
  make_resource_rvo(100) 内部的 r 直接构造在调用方的 result 位置
  return r → NRVO：什么都不做
  结果：只有一次构造，零额外操作
```

---

## 10. 常见陷阱

### 陷阱一：移动后继续使用对象

```cpp
Resource r(10);
Resource r2 = std::move(r);
// r 现在处于"有效但未指定"状态
// r.data == nullptr, r.size == 0（对于本例的实现）

// 危险：访问 r 的数据
for (int i = 0; i < r.size; i++) {  // r.size == 0，循环不执行——还算安全
    printf("%d\n", r.data[i]);       // r.data == nullptr，UB！
}

// 安全用法：移动后要么不再使用，要么重新赋值
r = Resource(5);  // 重新赋值，r 再次有效
```

### 陷阱二：移动构造忘记 noexcept

```cpp
// 忘记 noexcept 的后果
struct BadResource {
    int* data;
    BadResource(BadResource&& o) { // 没有 noexcept！
        data = o.data;
        o.data = nullptr;
    }
};

std::vector<BadResource> v;
// vector 扩容时：
// 因为移动构造不是 noexcept，vector 不敢用移动
// 它会使用拷贝构造（如果有）或报错
// 性能大打折扣！

// 正确：
struct GoodResource {
    int* data;
    GoodResource(GoodResource&& o) noexcept {  // 加上 noexcept
        data = o.data;
        o.data = nullptr;
    }
};
```

### 陷阱三：自移动（Self-Move）

```cpp
Resource r(10);
r = std::move(r);  // 自移动！

// 如果移动赋值实现不当：
Resource& operator=(Resource&& o) noexcept {
    delete[] data;       // 先释放自己的内存
    data = o.data;       // 如果 &o == this，o.data 已经是悬空指针！
    o.data = nullptr;
    return *this;
}

// 正确实现：先检查自移动
Resource& operator=(Resource&& o) noexcept {
    if (this != &o) {    // 自移动保护
        delete[] data;
        data = o.data;
        o.data = nullptr;
        size = o.size;
        o.size = 0;
    }
    return *this;
}
```

### 陷阱四：在容器中混用左值和右值

```cpp
std::vector<std::string> v;

std::string s = "hello";
v.push_back(s);            // 拷贝（s 还需要使用）
v.push_back(std::move(s)); // 移动（s 不再需要）
v.push_back("world");      // 直接构造（从 const char*）

// 最优：emplace_back 避免临时对象
v.emplace_back("world");   // 直接在 vector 内存上构造 string("world")
```

---

## 11. 总结

### 移动语义的核心收益

```mermaid
graph LR
    A["std::move(obj)"] --> B["告诉编译器:\nobj 的资源可以被窃取"]
    B --> C["调用移动构造/移动赋值"]
    C --> D["只拷贝指针/句柄\nO(1) 操作"]
    D --> E["原对象处于\n有效但空的状态"]
```

### 何时自动触发移动（而不是拷贝）

| 场景 | 触发条件 |
|------|---------|
| `return local_var` | 编译器自动尝试移动（NRVO 优先）|
| 传入 `T&&` 参数 | 显式右值引用重载 |
| `std::move(x)` | 显式要求移动 |
| `v.push_back(T{})` | 临时对象（prvalue）自动移动 |
| `v.emplace_back(args...)` | 完美转发，就地构造（最优）|

### 五条移动语义黄金规则

1. **移动构造/赋值必须标 noexcept**（让 `std::vector` 等能优化）
2. **移动后置空源对象的指针**（防止析构时 double-free）
3. **不要对 return 的局部变量显式 std::move**（阻止 NRVO）
4. **优先用 emplace_back 而不是 push_back**（就地构造，避免临时对象）
5. **遵循零法则**：用标准库类型组合，让编译器生成正确的特殊成员函数

---

## 附录：编译验证命令

```bash
# 查看 RVO 是否生效（计数器方式）
./phase05_test --gtest_filter=MoveRVO.RVO

# 查看汇编（-O2 下 std::move 是否真的没有指令）
g++ -O2 -S -masm=intel test.cpp
grep -A 5 "StdMoveIsCast" test.s

# 禁用拷贝省略，观察差异
g++ -O2 -fno-elide-constructors test.cpp -o test_no_rvo
./test_no_rvo --gtest_filter=MoveRVO.RVO
# 预期：moves=1（NRVO 失败，移动构造被调用）

# 检查移动构造是否 noexcept
# 用 static_assert:
static_assert(std::is_nothrow_move_constructible<Resource>::value,
              "Resource move ctor should be noexcept");
```
