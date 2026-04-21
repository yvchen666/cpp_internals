# Phase 01 — 值传递、引用传递与指针：代价的本质

## 目录

1. [核心问题：一次函数调用的代价](#1-核心问题一次函数调用的代价)
2. [值语义 vs 引用语义的本质区别](#2-值语义-vs-引用语义的本质区别)
3. [拷贝构造的汇编代价](#3-拷贝构造的汇编代价)
4. [引用的底层实现：隐式指针](#4-引用的底层实现隐式指针)
5. [RVO 与 NRVO](#5-rvo-与-nrvo)
6. [传参决策树](#6-传参决策树)
7. [小对象优化 SSO](#7-小对象优化-sso)
8. [实验结果与数据](#8-实验结果与数据)
9. [常见陷阱](#9-常见陷阱)
10. [总结规则表](#10-总结规则表)

---

## 1. 核心问题：一次函数调用的代价

调用一个函数时，参数如何传递是性能的关键决策点。考虑以下对比：

```cpp
// BigObj: 256 字节，远超寄存器宽度
struct BigObj { int data[64]; };

int sum_by_value(BigObj obj);        // 传值：256 字节被复制到栈
int sum_by_ref(const BigObj& obj);   // 传引用：8 字节指针被传递
```

对于 256 字节的对象，两种调用方式的开销差异巨大：
- **传值**：需要在调用点执行拷贝构造，将 256 字节全部复制
- **传引用**：只传递一个 8 字节指针（在 x86-64 上用寄存器传递）

这不仅仅是"有没有一次拷贝"的问题——当对象含有动态分配的内存（`std::string`、`std::vector`）时，深拷贝的代价可能是 O(N) 的堆分配 + 内存复制。

```mermaid
graph LR
    subgraph "by value (int f(BigObj x))"
        V1["调用方: 拷贝构造 256B 到栈"] --> V2["被调方: 独立副本"]
        V2 --> V3["返回时: 析构副本"]
    end
    subgraph "by reference (int f(const BigObj& x))"
        R1["调用方: lea rdi, [obj]"] --> R2["被调方: rdi 存 8B 地址"]
        R2 --> R3["访问: [rdi + offset]"]
    end
```

---

## 2. 值语义 vs 引用语义的本质区别

### 语义层面

| 特性 | 值语义 | 引用语义 |
|------|--------|----------|
| 独立性 | 每个变量持有独立副本 | 多个名字指向同一对象 |
| 修改影响 | 只影响本地副本 | 通过任意别名均可修改 |
| 生命周期 | 与变量绑定 | 必须保证引用对象存活 |
| 别名问题 | 无别名 (aliasing-free) | 存在别名，影响编译器优化 |
| 线程安全 | 副本天然隔离 | 需要同步保护 |

### 内存模型对比

```
值语义（栈上副本）:
┌─────────────────────────────────────┐
│  caller stack frame                 │
│  ┌──────────────────────────────┐   │
│  │  BigObj obj  [256B]          │   │ ← 原始对象
│  └──────────────────────────────┘   │
│                                     │
│  push args: 拷贝构造 256B 到下面     │
│  ┌──────────────────────────────┐   │
│  │  BigObj copy [256B] (栈参数) │   │ ← callee 看到的 obj
│  └──────────────────────────────┘   │
└─────────────────────────────────────┘

引用语义（指针传递）:
┌─────────────────────────────────────┐
│  caller stack frame                 │
│  ┌──────────────────────────────┐   │
│  │  BigObj obj  [256B]          │◄──┼── &obj = 0x7fff1234
│  └──────────────────────────────┘   │
│                                     │
│  push args: lea rdi, [obj]          │
│  ┌──────────────────────────────┐   │
│  │  rdi = 0x7fff1234 (8B 寄存器)│   │ ← callee 看到的是地址
│  └──────────────────────────────┘   │
└─────────────────────────────────────┘
```

### 别名对编译器优化的影响

引用语义引入了**别名问题**（aliasing），这会阻止编译器进行某些优化：

```cpp
// 编译器不能把 a 缓存在寄存器里——result 可能就是 a
void add(const int& a, const int& b, int& result) {
    result = a + b;
    // 如果 &result == &a，则 result=a+b 后 a 已改变
    // 编译器必须保守处理
}

// 值传递：无别名，编译器可以自由优化
void add_value(int a, int b, int& result) {
    result = a + b;  // a、b 是寄存器变量，result 可以自由写
}
```

`__restrict__` 关键字（C99 扩展，GCC/Clang 也支持）向编译器声明"无别名"：

```cpp
void vadd(const float* __restrict__ a,
          const float* __restrict__ b,
          float* __restrict__ c,
          int n) {
    for (int i = 0; i < n; i++)
        c[i] = a[i] + b[i];
    // 编译器现在可以自动向量化（AVX/SSE）
}
```

---

## 3. 拷贝构造的汇编代价

### x86-64 System V ABI 参数传递规则

| 参数类型 | 传递方式 | 寄存器 |
|---------|---------|-------|
| `int`, `long`, 指针 (≤8B) | 寄存器 | rdi, rsi, rdx, rcx, r8, r9 |
| `double`, `float` | XMM 寄存器 | xmm0-xmm7 |
| struct ≤16B（只含整数/指针） | 最多两个寄存器 | rdi+rsi 等 |
| struct >16B 或含构造函数 | 栈（内存拷贝） | — |

### 传值调用的完整汇编序列

以 `sum_by_value(BigObj obj)` 为例（`BigObj` = 256B）：

```nasm
; === 调用点 (call site) ===
; 步骤 1: 为栈参数分配空间
sub  rsp, 256               ; 256B 给 BigObj 参数

; 步骤 2: 调用拷贝构造函数
lea  rdi, [rsp]             ; rdi = 目标（栈上的参数槽）
lea  rsi, [rbp - 256]       ; rsi = 源（调用方的 obj）
call _ZN6BigObjC1ERKS_      ; BigObj::BigObj(const BigObj&)
; 拷贝构造内部：64 次 mov [rdi+N*4], [rsi+N*4]，共 256B

; 步骤 3: 调用函数
call _Z12sum_by_value6BigObj

; 步骤 4: 恢复栈
add  rsp, 256

; === 被调函数内部 ===
_Z12sum_by_value6BigObj:
    ; 参数 obj 已在 rsp+0 处（由调用方拷贝）
    ; 直接遍历 [rsp+0]..[rsp+252]
    xor  eax, eax
    lea  rdx, [rsp + 256]
.loop:
    add  eax, dword ptr [rsp]
    add  rsp_iter, 4
    cmp  rsp_iter, rdx
    jne  .loop
    ; 返回前还要析构 obj（虽然本例析构为空）
    ret
```

### 传引用调用的完整汇编序列

```nasm
; === 调用点 ===
; 只需一条指令准备参数
lea  rdi, [rbp - 256]       ; rdi = &obj（一条 LEA）
call _Z11sum_by_refRK6BigObj

; === 被调函数内部 ===
_Z11sum_by_refRK6BigObj:
    ; rdi = obj 的地址
    ; 所有访问通过 [rdi + offset]
    xor  eax, eax
    lea  rdx, [rdi + 256]
.loop:
    add  eax, dword ptr [rdi]
    add  rdi, 4
    cmp  rdi, rdx
    jne  .loop
    ret                     ; 无析构，无额外清理
```

### 指令开销统计

| 指标 | 传值（BigObj 256B） | 传引用 |
|------|-------------------|-------|
| 参数准备指令数 | 3（sub+lea+lea+call拷贝构造） | 1（lea） |
| 实际执行指令数（含拷贝） | ~70（64 次拷贝循环） | 1 |
| 栈帧额外消耗 | 256B | 0 |
| L1 缓存行污染 | 4 条缓存行（64B×4） | 0 |
| 析构代价 | 需要析构副本 | 无 |

---

## 4. 引用的底层实现：隐式指针

C++ 引用在底层**完全等同于指针**。这是最重要的认知之一。

### 汇编验证

```cpp
// 这两个函数生成完全相同的汇编
int sum_by_ref(const BigObj& obj) {
    int s = 0;
    for (int x : obj.data) s += x;
    return s;
}

int sum_by_ptr(const BigObj* obj) {
    int s = 0;
    for (int x : obj->data) s += x;
    return s;
}
```

用 `g++ -O2 -S -masm=intel` 编译后，两个函数的汇编**一字不差**：

```nasm
; 两个函数共用同一汇编实现
sum_by_ref_and_ptr:
    xor  eax, eax
    lea  rdx, [rdi + 256]
.L1:
    add  eax, DWORD PTR [rdi]
    add  rdi, 4
    cmp  rdi, rdx
    jne  .L1
    ret
```

### 引用 vs 指针：语言层面的差异

| 特性 | 引用 `T&` | 指针 `T*` |
|------|-----------|----------|
| 可为 null | 不可（语义上保证有效） | 可为 `nullptr` |
| 重绑定 | 不可（一旦绑定不可更改） | 可以 `p = &other` |
| 算术运算 | 不支持 | 支持 `p++`, `p+n` |
| 数组 | 不能是引用数组 `T& arr[N]` | 可以 `T* arr[N]` |
| 语法 | `ref.member`，更清晰 | `ptr->member` |
| 空安全 | 无需检查 null | 通常需要检查 |

### 引用的存储

引用**不一定**占用存储空间（当编译器能内联时），但作为成员变量或参数时确实占用：

```cpp
struct WithRef {
    int& r;       // 占用 8 字节（和指针一样）
};

struct WithPtr {
    int* p;       // 占用 8 字节
};

static_assert(sizeof(WithRef) == sizeof(WithPtr));  // 都是 8
```

### 引用坍塌规则（C++11，完美转发的基础）

```
T&  &   →  T&    （左值引用 + 左值引用 → 左值引用）
T&  &&  →  T&    （左值引用 + 右值引用 → 左值引用）
T&& &   →  T&    （右值引用 + 左值引用 → 左值引用）
T&& &&  →  T&&   （右值引用 + 右值引用 → 右值引用）
```

**简记**：只要出现左值引用，结果就是左值引用；只有两个右值引用叠加才得到右值引用。

```cpp
template<typename T>
void forward_demo(T&& arg) {
    // T 的推导规则：
    // 如果传入左值 int x：T=int&，T&&=int& &&=int& (坍塌)
    // 如果传入右值 int{}：T=int， T&&=int&&
    use(std::forward<T>(arg));
}
```

---

## 5. RVO 与 NRVO

### RVO 的 ABI 实现原理

在 x86-64 System V ABI 中，对于不能用寄存器返回的大型对象，调用方会在栈（或堆）上预分配空间，并将该空间的地址通过**隐式第一参数**（在 rdi 中，称为 "sret" — struct return）传入被调函数：

```
调用 BigObj result = make_obj_rvo() 的内存布局:

caller stack:
  ┌─────────────────────────────┐
  │  result [256B]  ← 预分配    │  地址 = 0x7fff8000
  └─────────────────────────────┘

调用时:
  rdi = 0x7fff8000  (隐式参数，告诉 make_obj_rvo 把对象放在哪)

make_obj_rvo 内部:
  BigObj obj → 编译器发现 obj 就是要返回的对象
  → 直接在 [rdi] = 0x7fff8000 处构造 obj
  → return obj → 什么都不做，对象已在正确位置
```

### 汇编对比（有 RVO vs 无 RVO）

```nasm
; === 有 RVO ===
make_obj_rvo:               ; rdi = 调用方的 result 地址
    mov  DWORD PTR [rdi], 0   ; data[0] = 0（构造函数初始化）
    ; ... 初始化 data[1..63]
    mov  DWORD PTR [rdi], 999 ; data[0] = 999
    ret                       ; 直接返回，对象已在 rdi 处

; === 无 RVO（禁用拷贝省略时）===
make_obj_rvo_no_rvo:        ; rdi = 调用方的 result 地址
    sub  rsp, 256             ; 为局部 obj 分配 256B
    ; 构造 obj（栈上）
    ; ...
    mov  rsi, rsp             ; rsi = 局部 obj 的地址
    call BigObj::BigObj(const BigObj&)  ; 拷贝构造到 rdi
    add  rsp, 256
    ret
```

### NRVO 成功 vs 失败的条件

```mermaid
flowchart TD
    A[函数返回局部对象] --> B{函数只有\n一个可能的\n返回对象?}
    B -- 是 --> C{该对象从未\n被取地址?}
    C -- 是 --> D{没有 return std::move?}
    D -- 是 --> E[NRVO 成功\n零开销]
    B -- 否 --> F[NRVO 失败]
    C -- 否 --> F
    D -- 否 --> F
    F --> G{有移动构造函数?}
    G -- 是 --> H[调用移动构造 O(1)]
    G -- 否 --> I[调用拷贝构造 O(N)]
```

### NRVO 失败的典型场景

```cpp
// 场景 1: 多个变量可能被返回 → NRVO 失败
BigObj make(bool flag) {
    BigObj a, b;
    if (flag) return a;   // 返回 a
    return b;             // 返回 b
    // 编译器无法将 a 和 b 都放在 result 槽
    // 必须移动（或拷贝）其中一个
}

// 场景 2: 条件赋值后返回 → NRVO 通常成功
BigObj make_good(bool flag) {
    BigObj result;
    if (flag) result.data[0] = 1;
    else      result.data[0] = 2;
    return result;  // 只有一个对象，NRVO 成功
}

// 场景 3: return std::move → 强制移动，阻止 NRVO
BigObj make_wrong() {
    BigObj result;
    return std::move(result);  // 错！这反而更慢
    // 没有 std::move：NRVO 零开销
    // 有 std::move：强制调用移动构造（O(N) for BigObj）
}
```

### C++17 强制 RVO

C++17 标准（P0135）要求在以下情况必须进行 copy elision（不再是"允许"而是"强制"）：

```cpp
BigObj f() {
    return BigObj{};  // C++17: 强制省略，BigObj{} 直接在返回位置构造
}

BigObj result = f();  // C++17: 强制省略，f() 的结果直接在 result 处构造
```

但 NRVO（命名 RVO）仍然只是允许的优化，不是强制的：

```cpp
BigObj g() {
    BigObj obj;   // 有名字
    return obj;   // NRVO：允许但不强制
}
```

---

## 6. 传参决策树

```mermaid
flowchart TD
    A[选择参数传递方式] --> B{函数内部\n需要修改对象?}
    B -- 是 --> C[T& 传非const引用]
    B -- 否 --> D{对象大小\n≤ 16字节?}
    D -- 是 --> E{是否需要在\n函数内保留副本?}
    E -- 否 --> F[T 传值\n寄存器传递零开销]
    E -- 是 --> F
    D -- 否 --> G{函数是否\n需要存储该值?}
    G -- 否 --> H[const T& 传常量引用\n只传 8B 指针]
    G -- 是 --> I[T 传值 + std::move\nSink Parameter 模式]
    H --> J{参数是否\n可能为空?}
    J -- 可能 --> K[const T* 传指针\n加 nullptr 检查]
    J -- 否 --> H
```

### Sink Parameter 模式详解

当函数需要**存储**参数的副本时，"sink parameter"模式是最优选择：

```cpp
class MyClass {
    std::string name_;
    std::vector<int> data_;
public:
    // 旧写法 1：只支持左值，总是拷贝
    void set_name_v1(const std::string& name) {
        name_ = name;           // 总是深拷贝
    }

    // 旧写法 2：支持右值，但需要重载
    void set_name_v2(const std::string& name) { name_ = name; }
    void set_name_v2(std::string&& name)       { name_ = std::move(name); }

    // 新写法（sink parameter）：一个函数，最优性能
    void set_name(std::string name) {           // 按值接收
        name_ = std::move(name);                // 移动（O(1)）
    }
};

MyClass obj;
std::string s = "hello";
obj.set_name(s);              // s 是左值: 拷贝一次（进参数）+ 移动一次（进成员）
obj.set_name(std::move(s));   // s 是右值: 移动一次（进参数）+ 移动一次（进成员）
obj.set_name("world");        // 字面量: 直接构造（进参数）+ 移动一次（进成员）
// 对比旧写法 1：左值都需要拷贝两次（进参数 + 进成员）
```

---

## 7. 小对象优化 SSO

### std::string 的三种内部表示（以 libstdc++ 为例）

```
std::string 对象大小: 32 字节（典型）

短字符串（长度 ≤ 15，SSO 激活）:
  ┌────────────────────────────────┐
  │ size    (8B)                   │  实际长度
  │ capacity(8B)                   │  通常是 15（SSO 容量）
  │ buffer[16] ← 内嵌缓冲区       │  直接存储字符 + '\0'
  └────────────────────────────────┘
  无堆分配！data() 返回 &buffer[0]

长字符串（长度 > 15，堆分配）:
  ┌────────────────────────────────┐
  │ size    (8B)                   │  实际长度
  │ capacity(8B)                   │  堆缓冲区容量
  │ ptr     (8B) → 堆上的字符数组 │
  └────────────────────────────────┘
  data() 返回 ptr
```

### SSO 对移动语义的微妙影响

```
移动操作对比:

长字符串移动（有 SSO 优势）:
  src: [size=100][cap=127][ptr=0xABCD] → data 在堆上
  移动: 只需拷贝 3 个字段（24B），ptr 转移所有权
  src 变成: [size=0][cap=0][ptr=nullptr]
  代价: O(1)，仅指针操作

短字符串移动（SSO 无法优化）:
  src: [size=10][cap=15][buffer="hello wor\0"]
  移动: 必须 memcpy 整个 buffer（因为 buffer 在 src 对象内！）
  代价: O(15)，与拷贝相同！
```

**重要结论**：对于短字符串（≤15 字符），`std::move` 并不比拷贝快！这是 SSO 的一个隐藏代价。

### SSO 阈值检测

```cpp
// 检测当前平台的 SSO 阈值
void detect_sso_threshold() {
    for (int len = 0; len <= 32; len++) {
        std::string s(len, 'x');
        bool is_sso = ((char*)&s <= s.data() &&
                        s.data() < (char*)&s + sizeof(s));
        printf("len=%2d: %s\n", len, is_sso ? "SSO" : "heap");
    }
    // libstdc++: 0-15 → SSO, 16+ → heap
    // libc++ (LLVM): 0-22 → SSO, 23+ → heap
    // MSVC STL: 0-15 → SSO, 16+ → heap
}
```

---

## 8. 实验结果与数据

### 测试用例逐一分析

#### `ByValueCopies` — 传值必然拷贝

```cpp
BigObj obj;          // g_construct_count = 1
reset_counts();
int s = sum_by_value(obj);  // 进入函数时触发 BigObj(const BigObj&)
EXPECT_EQ(g_copy_count, 1); // 确认拷贝了一次
```

拷贝构造的代价：
- 执行 `BigObj(const BigObj&)`：循环 64 次赋值 + 计数器递增
- 实际数据 256B 的拷贝（4 条缓存行）

#### `ByRefNoCopy` — 传引用零拷贝

```cpp
reset_counts();
int s = sum_by_ref(obj);
EXPECT_EQ(g_copy_count, 0); // 无拷贝
EXPECT_EQ(g_move_count, 0); // 无移动
```

汇编层面：只有 `lea rdi, [obj]`，然后直接 `call sum_by_ref`。

#### `RVO` — 返回值优化实测

```
典型输出:
  RVO: construct=1, copy=0, move=0

说明编译器成功做了 NRVO：
  make_obj_rvo() 中的 obj 直接构造在 result 的栈位置
  return obj 不触发任何额外操作
```

#### `SizeMatters` — 为什么大小很重要

```
sizeof(int)    = 4    → 寄存器传递，传值零开销
sizeof(BigObj) = 256  → 需要 32 个 QWORD 拷贝，传引用更优
```

### 性能数据估算（x86-64，GCC 12，-O2）

| 操作 | 时钟周期 | 内存带宽消耗 | 缓存行污染 |
|------|---------|------------|---------|
| `int` 传值 | 0 | 0 | 0 |
| `double` 传值 | 0 | 0 | 0 |
| `BigObj`(256B) 传值 | 40-60 | 256B | 4 条 64B 缓存行 |
| `BigObj` 传引用 | 0-1 | 8B | 0 |
| `BigObj` 拷贝构造 | 40-60 | 256B 读 + 256B 写 | 8 条缓存行 |
| `std::string`(长) 传值 | 100-300 | 堆分配 + memcpy | 多条缓存行 |

---

## 9. 常见陷阱

### 陷阱一：返回局部引用（悬空引用，UB）

```cpp
// 致命错误：返回局部变量的引用
const BigObj& get_obj_bad() {
    BigObj obj;     // 栈上的局部变量
    return obj;     // obj 在此函数返回后析构
}                   // 调用方持有悬空引用 → UB

// 正确做法：返回值（NRVO）
BigObj get_obj_good() {
    BigObj obj;
    return obj;     // NRVO，通常零开销
}
```

### 陷阱二：对临时对象绑定非 const 引用

```cpp
void process(BigObj& obj);       // 非 const 引用

process(BigObj{});               // 编译错误！临时对象不能绑定到非 const 引用
process(make_obj_rvo());         // 编译错误！

void process_const(const BigObj& obj);
process_const(BigObj{});         // OK：const ref 可以绑定临时对象，
                                 // 生命周期延长到语句结束
```

### 陷阱三：`std::move` 后继续使用对象

```cpp
std::vector<int> v1 = {1, 2, 3};
std::vector<int> v2 = std::move(v1);  // v1 的内部指针被转移

// v1 现在处于"有效但未指定"状态
// v1.size() 可能是 0，也可能是其他值（取决于实现）
// 使用 v1 不是 UB，但结果不可预期
// 正确做法：std::move 后不再使用 v1，或重新赋值

v1 = {4, 5, 6};  // 重新赋值后可以正常使用
```

### 陷阱四：`return std::move(x)` 阻止 NRVO

```cpp
// 错误：阻止了 NRVO，反而更慢
std::vector<int> make_vec_wrong() {
    std::vector<int> result;
    result.push_back(42);
    return std::move(result);  // 强制调用移动构造！
}

// 正确：让编译器自己做 NRVO
std::vector<int> make_vec_right() {
    std::vector<int> result;
    result.push_back(42);
    return result;  // 编译器自动 NRVO，零开销
}
```

### 陷阱五：小对象传引用反而更慢

```cpp
// 对于 int 这样的小类型，传引用反而引入了额外的间接寻址
int square_ref(const int& x) {
    return x * x;
    // 汇编: mov eax, [rdi]; imul eax, eax
    // 需要从内存加载 x（即使 x 在寄存器里）
}

int square_val(int x) {
    return x * x;
    // 汇编: imul edi, edi
    // x 直接在寄存器，无需访问内存
}
```

---

## 10. 总结规则表

### 参数传递黄金规则

| 场景 | 推荐方式 | 原因 |
|------|---------|------|
| 基础类型（int, double, 指针） | 传值 `T` | 寄存器传递，零开销 |
| 小型 POD struct（≤16B） | 传值 `T` | 最多两个寄存器，零开销 |
| 大型对象（>16B），只读 | 传 `const T&` | 只传 8B 地址 |
| 大型对象（>16B），需要修改 | 传 `T&` | 直接修改原对象 |
| 需要在函数内存储副本 | 传值 `T` + `std::move` | Sink parameter，一次操作 |
| 字符串（只读） | `std::string_view` | 零开销，C++17 |
| 可选参数（可能为 null） | 传 `T*` 或 `std::optional<T>` | 明确表达可选语义 |

### 返回值规则

| 场景 | 推荐方式 |
|------|---------|
| 返回局部变量 | 直接 `return local_var`，让编译器做 NRVO |
| 不要写 | `return std::move(local_var)` |
| 不要返回 | 局部变量的引用 |
| 多个 return 路径 | 尽量统一到一个变量，保证 NRVO |

### NRVO 检查清单

- [ ] 函数只有一个可能的返回对象（不是 `if(a) return x; return y;`）
- [ ] 该对象没有被取地址（`&result` 会影响 NRVO）
- [ ] 没有 `return std::move(result)` 这样的代码
- [ ] 对象类型有移动构造函数（退路：移动而不是拷贝）
- 满足以上条件 → NRVO 大概率生效，等同于零开销

---

## 附录：编译验证命令

```bash
# 查看传值 vs 传引用的汇编差异（Intel 语法更易读）
g++ -O2 -S -masm=intel phase01_value_ref_ptr/test.cpp -o /tmp/phase01.s
grep -A 20 "sum_by_value\|sum_by_ref" /tmp/phase01.s

# 统计对象大小
echo '#include <string>
#include <vector>
int main() {
    printf("string=%zu vector<int>=%zu\n", sizeof(std::string), sizeof(std::vector<int>));
}' | g++ -x c++ - -o /tmp/sizes && /tmp/sizes

# 禁用拷贝省略对比（C++14 及之前有效）
g++ -O2 -fno-elide-constructors -DCOUNT test.cpp -o test_no_rvo
g++ -O2                          -DCOUNT test.cpp -o test_rvo
# 对比两者的构造次数输出

# 查看函数符号（验证拷贝构造/移动构造是否存在）
nm -C phase01_test | grep "BigObj::"
```
