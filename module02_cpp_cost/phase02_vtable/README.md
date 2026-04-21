# Phase 02 — 虚函数与 vtable：多态的代价

## 目录

1. [虚函数机制概述](#1-虚函数机制概述)
2. [vtable 的完整内存布局](#2-vtable-的完整内存布局)
3. [虚函数调用的完整汇编序列](#3-虚函数调用的完整汇编序列)
4. [多重继承时的 vtable 布局](#4-多重继承时的-vtable-布局)
5. [虚继承与 vtable](#5-虚继承与-vtable)
6. [dynamic_cast 的实现原理](#6-dynamic_cast-的实现原理)
7. [typeid 的实现](#7-typeid-的实现)
8. [虚析构函数为何必要](#8-虚析构函数为何必要)
9. [内联虚函数的限制](#9-内联虚函数的限制)
10. [实验：手动遍历 vtable](#10-实验手动遍历-vtable)
11. [性能开销分析](#11-性能开销分析)
12. [总结](#12-总结)

---

## 1. 虚函数机制概述

C++ 多态（运行时多态）通过**虚函数表（vtable）**实现。每个含有虚函数的类都有一个 vtable，每个该类的对象都含有一个指向其类的 vtable 的指针（vptr）。

```mermaid
graph TD
    subgraph "内存中的对象"
        OB["Base 对象\n[vptr|base_data]"]
        OD["Derived 对象\n[vptr|base_data|derived_data]"]
    end
    subgraph "vtable 区域（只读数据段）"
        VB["Base::vtable\n[&func_a][&func_b][&~Base]"]
        VD["Derived::vtable\n[&Derived::func_a][&Base::func_b][&~Derived][&func_c]"]
    end
    OB -->|vptr| VB
    OD -->|vptr| VD
```

### 核心概念

- **vtable**：一个函数指针数组，每个含虚函数的类有且仅有一份（存放在 `.rodata` 或 `.data.rel.ro` 段）
- **vptr**：每个含虚函数的对象内部有一个隐式指针，指向该类的 vtable（存放在对象的起始 8 字节）
- **虚函数调用**：通过 vptr 查找 vtable，再通过 vtable 查找函数地址，共 3 次间接寻址

---

## 2. vtable 的完整内存布局

### GCC Itanium C++ ABI vtable 结构

```
vtable 的完整结构（以 Derived 为例）:

地址偏移   内容
─────────────────────────────────────────────────
vtable[-2] = offset_to_top    （到最派生对象顶部的偏移量，用于 dynamic_cast）
vtable[-1] = typeinfo_ptr     （指向 std::type_info 对象的指针）
vtable[0]  = &Derived::func_a （覆盖了 Base::func_a）
vtable[1]  = &Base::func_b    （Derived 未覆盖，用 Base 的版本）
vtable[2]  = &Derived::~Derived（完整析构函数 — 析构但不释放内存）
vtable[3]  = &Derived::~Derived（删除析构函数 — 析构 + delete）
vtable[4]  = &Derived::func_c  （Derived 新增的虚函数）
```

注意：vtable 指针（vptr）指向 vtable[0]，即第一个虚函数槽。`offset_to_top` 和 `typeinfo_ptr` 位于 vtable 的"负"偏移处。

### 本实验对应的 vtable 布局

```cpp
struct Base {
    virtual int func_a() { return 1; }   // vtable[0]
    virtual int func_b() { return 2; }   // vtable[1]
    virtual ~Base() {}                   // vtable[2], vtable[3]
    int base_data = 10;
};

struct Derived : Base {
    int func_a() override { return 100; }  // 替换 vtable[0]
    // func_b 未覆盖                       // vtable[1] 保留 Base::func_b
    virtual int func_c() { return 300; }  // vtable[4]（新增）
    int derived_data = 20;
};
```

对象内存布局：

```
Base 对象（16 字节）:
┌───────────────┬───────────┐
│ vptr (8B)     │base_data  │  + 4B padding
└───────────────┴───────────┘
偏移: 0          8

Derived 对象（16 字节或 20 字节，取决于对齐）:
┌───────────────┬───────────┬──────────────┐
│ vptr (8B)     │base_data  │ derived_data  │
└───────────────┴───────────┴──────────────┘
偏移: 0          8           12
```

实验中 `sizeof(Base) = 16`，`sizeof(Derived) = 16`（编译器将 base_data(4) + derived_data(4) = 8B，与 vptr(8B) 共 16B，恰好不需要额外 padding）。

### typeinfo 指针的用途

vtable[-1] 指向一个 `std::type_info` 对象，包含：
- 类的名字（mangled name）
- 父类的 `type_info` 指针链（用于 `dynamic_cast` 的类型层次查找）

---

## 3. 虚函数调用的完整汇编序列

### 调用 `p->func_a()`（p 是 `Base*`，实际指向 `Derived`）

```nasm
; C++ 代码: int result = p->func_a();

; 步骤 1: 加载 vptr（对象起始处的 8 字节）
mov  rax, QWORD PTR [rdi]      ; rax = *p（vptr，指向 vtable）
                                ; 第 1 次内存访问（读 vptr）

; 步骤 2: 从 vtable 中读取函数指针
mov  rax, QWORD PTR [rax]      ; rax = vtable[0]（func_a 的地址）
                                ; 第 2 次内存访问（读 vtable 条目）
; 如果是 func_b: mov rax, QWORD PTR [rax + 8]  （偏移 8 字节）

; 步骤 3: 通过函数指针调用函数
; 注意: rdi 仍然是 p（this 指针）
call rax                        ; 间接调用
                                ; 第 3 次间接（间接跳转）
```

**三次间接寻址（3-indirection）**：
1. `[p]` — 读取 vptr
2. `[vptr + offset]` — 读取函数指针
3. `call fn_ptr` — 跳转

对比非虚函数调用：
```nasm
; 非虚函数: int result = p->non_virtual_func();
call _ZN4Base16non_virtual_funcEv   ; 直接调用，编译期确定地址
```

### 完整调用序列对比

```mermaid
sequenceDiagram
    participant Caller
    participant vptr as 对象内 vptr
    participant vtable as Derived::vtable
    participant func as Derived::func_a

    Caller->>vptr: 读取 vptr (MOV rax, [p])
    vptr-->>Caller: vptr = 0x403020
    Caller->>vtable: 读取函数指针 (MOV rax, [rax])
    vtable-->>Caller: fn_ptr = 0x401234
    Caller->>func: 间接调用 (CALL rax)
    func-->>Caller: return 100
```

### 为什么虚函数调用慢

| 因素 | 非虚函数 | 虚函数 |
|------|---------|--------|
| 函数地址确定时机 | 编译期 | 运行期 |
| 额外内存访问 | 0 | 2次（vptr + vtable槽） |
| 分支预测 | 直接跳转，CPU可预测 | 间接跳转，预测较难 |
| 内联可能性 | 总是可以内联 | 通常无法内联（devirtualize 例外） |
| 指令缓存效果 | 好（固定跳转目标） | 较差（目标在运行时确定）|

### 去虚化（Devirtualization）

编译器在以下情况可以将虚函数调用转为直接调用：

```cpp
Derived d;
d.func_a();          // 编译器知道 d 的静态类型，直接调用

Base* p = new Derived();
p->func_a();         // 编译器不知道 *p 的动态类型，仍是虚调用

// 但如果编译器能证明 p 一定指向 Derived：
auto d2 = std::make_unique<Derived>();
d2->func_a();        // LTO/IPO 下，编译器可能去虚化
```

---

## 4. 多重继承时的 vtable 布局

### 多重继承示例

```cpp
struct A {
    virtual void fa() {}
    int a_data;
};

struct B {
    virtual void fb() {}
    int b_data;
};

struct C : A, B {
    void fa() override {}  // 覆盖 A::fa
    void fb() override {}  // 覆盖 B::fb
    int c_data;
};
```

C 对象的内存布局（包含两个子对象，各有自己的 vptr）：

```
C 对象内存布局:
┌─────────────────────────────────────────────┐
│ A 子对象:                                    │
│   vptr_A (8B) → C-in-A vtable               │
│   a_data  (4B)                              │
│   padding (4B)                              │
├─────────────────────────────────────────────┤
│ B 子对象:                                    │
│   vptr_B (8B) → C-in-B vtable               │
│   b_data  (4B)                              │
│   padding (4B)                              │
├─────────────────────────────────────────────┤
│ c_data (4B)                                 │
│ padding (4B)                                │
└─────────────────────────────────────────────┘

C-in-A vtable（从 A 继承的部分）:
  vtable[-1] = typeinfo for C
  vtable[0]  = C::fa        ← 覆盖 A::fa

C-in-B vtable（从 B 继承的部分）:
  vtable[-1] = typeinfo for C
  vtable[-2] = offset_to_top（负数，B 子对象到 C 顶部的偏移）
  vtable[0]  = thunk for C::fb  ← 调整 this 指针的 thunk
```

### Thunk：this 指针调整

当通过 `B*` 指针调用 `C::fb()` 时，this 指针指向 C 对象的 B 子对象部分，但 `C::fb()` 期望 this 指向 C 对象的顶部。编译器生成一个 **thunk** 来调整：

```nasm
; thunk for C::fb (B 子对象调用路径):
C_fb_thunk:
    sub  rdi, 16          ; 减去 B 子对象在 C 中的偏移（16 字节）
    ; 现在 rdi 指向 C 对象的顶部
    jmp  _ZN1C2fbEv       ; 跳转到真正的 C::fb
```

---

## 5. 虚继承与 vtable

虚继承用于解决**菱形继承**（Diamond Inheritance）问题：

```cpp
struct Base   { virtual void f(); int data; };
struct Left   : virtual Base { void f() override; };
struct Right  : virtual Base { };
struct Diamond : Left, Right { };
// 没有虚继承: Diamond 有两份 Base（Left::Base 和 Right::Base）
// 有虚继承: Diamond 只有一份 Base
```

虚继承下，虚基类子对象的位置在运行时才能确定（因为 Diamond 可能进一步被继承）。vtable 中需要包含**虚基类偏移表**（VTT — Virtual Table Table）：

```
Diamond 对象布局（虚继承）:
┌─────────────────────────────────────┐
│ Left 子对象: vptr_L (8B)            │
│              left_data              │
├─────────────────────────────────────┤
│ Right 子对象: vptr_R (8B)           │
│               right_data            │
├─────────────────────────────────────┤
│ Base 子对象 (共享): vptr_B (8B)      │ ← 只有一份！
│                     base_data        │
└─────────────────────────────────────┘

vtable 中增加了 vbase_offset：
  vbase_offset: 从 Left/Right 子对象到 Base 子对象的偏移
  访问 Base 成员: this + vbase_offset
```

虚继承的代价：
- 每次访问虚基类成员需要额外一次间接寻址
- vtable 更大（包含 vbase_offset）
- 构造/析构顺序复杂

---

## 6. dynamic_cast 的实现原理

### 向下转型（Downcasting）

```cpp
Base* p = new Derived();
Derived* d = dynamic_cast<Derived*>(p);  // 安全的向下转型
```

`dynamic_cast` 的运行时步骤：

```mermaid
flowchart TD
    A["dynamic_cast<Derived*>(p)"] --> B["1. 读取 p 的 vptr"]
    B --> C["2. 从 vtable[-2] 读取 offset_to_top"]
    C --> D["3. 计算最派生对象的地址:\nmost_derived = p - offset_to_top"]
    D --> E["4. 从 vtable[-1] 读取 typeinfo"]
    E --> F["5. 调用 __dynamic_cast:\n比较 typeinfo 链，\n判断 Derived 是否在继承链中"]
    F --> G{找到 Derived?}
    G -- 是 --> H["返回正确偏移后的指针"]
    G -- 否 --> I["返回 nullptr"]
```

`__dynamic_cast` 的实现依赖于 `type_info` 中存储的继承关系信息：

```cpp
// 伪代码：__dynamic_cast 的核心逻辑
void* __dynamic_cast(const void* src,
                     const __class_type_info* src_type,
                     const __class_type_info* dst_type,
                     ptrdiff_t src2dst_offset) {
    // 遍历继承树
    // 比较 typeinfo 指针
    // 处理多重继承和虚继承的路径
    // 返回 dst_type 类型的指针，或 nullptr
}
```

### dynamic_cast 的代价

| 操作 | 代价 |
|------|------|
| 向上转型 `Derived* → Base*` | 编译期零开销（静态计算偏移） |
| 同类型转型 | 运行时检查，O(1) |
| 简单单继承向下转型 | 运行时检查，O(1) |
| 多重/虚继承向下转型 | 运行时遍历继承树，O(继承深度) |
| `dynamic_cast<void*>` | 返回最派生对象地址，O(1) |

### 避免 dynamic_cast 的设计模式

```cpp
// 方案 1：访问者模式（Visitor Pattern）
struct Visitor {
    virtual void visit(Derived&) = 0;
};

struct Base {
    virtual void accept(Visitor& v) = 0;
};

// 方案 2：使用 std::variant（C++17，类型安全，无继承）
using Shape = std::variant<Circle, Rectangle, Triangle>;

// 方案 3：显式类型标签
struct Base {
    enum class Type { Base, Derived, OtherDerived };
    Type type;
    // 手动 if (type == Type::Derived) → 等价但更快
};
```

---

## 7. typeid 的实现

### `typeid` 的工作原理

```cpp
Base* p = new Derived();
const std::type_info& ti = typeid(*p);
printf("%s\n", ti.name());  // "7Derived"（mangled）
```

实现步骤：
1. 读取 `p` 的 vptr
2. 从 `vtable[-1]` 读取 `typeinfo_ptr`
3. 返回 `*typeinfo_ptr`（这是一个 `std::type_info` 对象）

### type_info 的结构

```cpp
// 简化的 type_info 结构（GCC ABI）
class type_info {
public:
    virtual ~type_info();
    const char* __name;    // mangled 类名

    // 子类根据继承类型不同
};

// 带继承信息的子类（用于 dynamic_cast）
class __si_class_type_info : public type_info {
    const type_info* __base_type;  // 单一基类
};

class __vmi_class_type_info : public type_info {
    unsigned int __flags;
    unsigned int __base_count;
    __base_class_type_info __base_info[];  // 多个基类信息
};
```

### typeid 的汇编实现

```nasm
; typeid(*p):
mov  rax, QWORD PTR [rdi]     ; rax = vptr
mov  rax, QWORD PTR [rax - 8] ; rax = vtable[-1] = typeinfo_ptr
; 返回 rax（指向 type_info 对象的指针）
```

---

## 8. 虚析构函数为何必要

### 没有虚析构时的问题

```cpp
struct NonVirtualBase {
    int x;
    ~NonVirtualBase() { printf("Base dtor\n"); }  // 非虚！
};

struct NonVirtualDerived : NonVirtualBase {
    int* large_data;
    NonVirtualDerived() : large_data(new int[1000]) {}
    ~NonVirtualDerived() {
        delete[] large_data;  // 这会被跳过！
        printf("Derived dtor\n");
    }
};

NonVirtualBase* p = new NonVirtualDerived();
delete p;  // 只调用 ~NonVirtualBase()，内存泄漏！UB！
```

### 问题的根源

```nasm
; delete p（p 的静态类型是 NonVirtualBase*，没有 vtable）
mov  rdi, p
call _ZN14NonVirtualBaseD1Ev  ; 直接调用 ~NonVirtualBase（编译期确定！）
call _ZdlPv                    ; operator delete
; ~NonVirtualDerived 从未被调用！
```

### 虚析构的正确实现

```cpp
struct Base {
    virtual ~Base() {}  // 关键！虚析构
};

struct Derived : Base {
    int* data;
    Derived() : data(new int[1000]) {}
    ~Derived() override { delete[] data; }  // 通过 vtable 正确调用
};

Base* p = new Derived();
delete p;
// 1. 调用 vtable[2]（删除析构函数，thunk）
// 2. thunk 调用 ~Derived()（释放 data）
// 3. thunk 调用 ~Base()
// 4. thunk 调用 operator delete(p)
```

### vtable 中的两种析构函数

GCC ABI 为每个虚析构函数生成两个 vtable 条目：

| 条目 | 名称 | 功能 |
|------|------|------|
| `vtable[D1]` | 完整析构函数（complete destructor） | 析构对象，不释放内存（用于栈对象、子对象析构） |
| `vtable[D0]` | 删除析构函数（deleting destructor） | 析构对象 + 调用 `operator delete`（用于 `delete p`） |

```nasm
; 删除析构函数的实现（D0，thunk）
_ZN7DerivedD0Ev:
    push   rbx
    mov    rbx, rdi        ; 保存 this
    call   _ZN7DerivedD1Ev ; 调用完整析构（释放 data）
    mov    rdi, rbx        ; 恢复 this
    call   _ZdlPv          ; operator delete(this)
    pop    rbx
    ret
```

---

## 9. 内联虚函数的限制

### 虚函数可以声明为 inline，但通常无效

```cpp
struct Base {
    virtual inline int f() { return 42; }  // inline 声明
};
```

虚函数内联的可能性：

| 场景 | 是否可内联 |
|------|----------|
| 通过对象直接调用：`Base b; b.f()` | 可以（静态类型已知） |
| 通过引用/指针调用：`Base& b; b.f()` | 通常不能（动态派发） |
| 编译器通过去虚化确定实际类型 | 可以内联 |
| LTO（链接时优化）看到全程序 | 可能内联 |

```cpp
Derived d;
Base* p = &d;
p->f();  // 虽然编译器"知道" p 指向 Derived，但 inline 声明没有用
         // 实际上仍然通过 vtable 派发（除非编译器足够聪明地去虚化）
```

### 何时虚函数会被内联（去虚化）

```cpp
// 编译器可以去虚化的情况：
void process(const Derived& d) {
    d.func_a();  // d 的静态类型是 Derived，直接调用，可内联
}

// -O3 + LTO 下，编译器有时能跨 TU 去虚化：
// 如果整个程序中 Base* 只指向 Derived 类型的对象
```

---

## 10. 实验：手动遍历 vtable

### 测试代码分析

```cpp
TEST(VTable, ManualDispatch) {
    Derived d;
    // 读取 vtable 指针
    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(&d);

    // vtable 布局（GCC ABI，基于实验观察）:
    // vtable[-2] = offset_to_top (通常是 0 对于最派生对象)
    // vtable[-1] = typeinfo pointer
    // vtable[0]  = Derived::func_a  ← 覆盖了 Base::func_a
    // vtable[1]  = Base::func_b     ← Derived 未覆盖
    // vtable[2]  = ~Derived (D1, 完整析构)
    // vtable[3]  = ~Derived (D0, 删除析构)
    // vtable[4]  = Derived::func_c  ← Derived 新增

    typedef int (*func_t)(void*);
    func_t fn_a = reinterpret_cast<func_t>(vtable[0]);
    int result = fn_a(&d);  // 手动传 this 指针
    EXPECT_EQ(result, 100);
}
```

### vtable 内容可视化

```
Base::vtable （只读段，.rodata）:
地址         内容                     含义
0x403000  [0xFFFFFFFF...] (0)        offset_to_top = 0
0x403008  [0x404100]                  typeinfo for Base
0x403010  [0x401234] ← vptr 指这里   Base::func_a
0x403018  [0x401256]                  Base::func_b
0x403020  [0x401278]                  Base::~Base (D1)
0x403028  [0x401290]                  Base::~Base (D0)

Derived::vtable:
0x403100  [0xFFFFFFFF...] (0)        offset_to_top = 0
0x403108  [0x404200]                  typeinfo for Derived
0x403110  [0x401300] ← vptr 指这里   Derived::func_a  ← 替换了
0x403118  [0x401256]                  Base::func_b     ← 保留原来的
0x403120  [0x401340]                  Derived::~Derived (D1)
0x403128  [0x401360]                  Derived::~Derived (D0)
0x403130  [0x401380]                  Derived::func_c  ← 新增
```

### 实验验证步骤

```bash
# 编译测试
g++ -O0 -g phase02_vtable/test.cpp -o /tmp/vtable_test -lgtest -lpthread

# 运行实验
/tmp/vtable_test --gtest_filter=VTable.*

# 查看 vtable 在二进制中的位置
readelf -S /tmp/vtable_test | grep -E "rodata|data.rel"
objdump -s -j .rodata /tmp/vtable_test | head -50

# 查看 vtable 符号
nm -C /tmp/vtable_test | grep "vtable for"
# 输出类似:
# 0000000000403000 V vtable for Base
# 0000000000403060 V vtable for Derived
```

---

## 11. 性能开销分析

### 虚函数调用 vs 非虚函数调用

| 指标 | 非虚函数 | 虚函数 | 比值 |
|------|---------|--------|------|
| 内存访问次数 | 0 | 2（vptr + vtable槽） | — |
| 额外时钟周期 | 0 | 2-5（缓存热时） | — |
| 分支预测可能性 | 100%（直接调用） | ~70-90%（间接调用）| — |
| 内联可能性 | 始终可能 | 通常不可能 | — |
| 指令缓存效果 | 最优 | 间接跳转影响 | — |

### 对象大小的代价

```cpp
struct Without { int data; };           // sizeof = 4
struct With { virtual void f(); int data; };  // sizeof = 16
// vptr 占用 8 字节，加上对齐，开销可能是 12 字节
```

| 对象 | 大小 | 额外开销 | 占比 |
|------|------|---------|------|
| `struct { int x; }` | 4B | 0 | 0% |
| `struct { virtual void f(); int x; }` | 16B | 12B（vptr+padding）| 300% |
| `struct { virtual void f(); char arr[64]; }` | 72B | 8B（vptr）| 12.5% |
| `struct { virtual void f(); int arr[64]; }` | 264B | 8B | 3% |

结论：**对于小对象，vptr 的存储开销不可忽视**；对于大对象，比例相对较小。

### 缓存友好性的影响

```
最坏情况（vtable 缓存未命中）:
  读 vptr:    L1 命中 ~4 ns
  读 vtable:  L1 未命中, L2 命中 ~12 ns
  执行函数:   函数本身可能 L1-I 未命中 ~4-12 ns
  总计: ~20-30 ns（对比非虚函数的 2-5 ns）

最好情况（所有缓存命中）:
  读 vptr:    L1 命中 ~1 ns
  读 vtable:  L1 命中 ~1 ns（vtable 通常被预热）
  总计: ~3-5 ns（与非虚函数相差不大）
```

---

## 12. 总结

### 关键结论

1. **vtable 机制**：每个含虚函数的类有一个 vtable（只读数据），每个对象有一个 vptr（8B 开销）
2. **三次间接寻址**：虚函数调用 = 读 vptr + 读 vtable 条目 + 间接跳转
3. **vtable 完整结构**：包含 `offset_to_top`、`typeinfo`、虚函数指针（按声明顺序）、两个析构函数
4. **多重继承**：每个基类子对象有自己的 vptr，this 调整通过 thunk 完成
5. **dynamic_cast**：通过 typeinfo 链表遍历继承树，O(继承深度)
6. **虚析构**：通过 Base 指针 delete 派生类对象**必须**有虚析构，否则 UB

### 何时使用虚函数

| 场景 | 建议 |
|------|------|
| 需要运行时多态（插件系统、策略模式） | 使用虚函数 |
| 继承层次固定，类型在编译期已知 | 考虑模板（静态多态）|
| 性能关键路径，对象小，调用频繁 | 避免虚函数，用模板/`std::variant` |
| 公共接口库（不暴露实现细节） | 使用虚函数（pImpl 模式）|

### 虚函数检查清单

- [ ] 基类的析构函数是否为虚函数？
- [ ] 是否在性能关键路径上过度使用虚函数？
- [ ] 是否可以用 `final` 关键字帮助编译器去虚化？
- [ ] 是否需要 `dynamic_cast`？如果频繁使用，考虑重新设计
- [ ] 多重继承时是否考虑了 thunk 和对象布局的复杂性？
