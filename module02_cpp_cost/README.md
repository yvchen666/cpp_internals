# Module 02 — C++ 代价模型：你写的每一行代码背后的开销

## 模块简介

本模块系统地剖析 C++ 中六类最常见的"隐性代价"：值传递与引用、虚函数多态、模板实例化、异常机制、移动语义以及并发内存模型。每个 Phase 通过可运行的实验代码，结合汇编、内存布局和性能测量，将抽象的概念转化为具体可量化的认知。

**核心理念**：性能优化的前提是精确理解代价。不知道一次虚函数调用比直接调用慢多少、不知道 `std::move` 在汇编层面做了什么，就无法做出正确的权衡。

---

## 模块结构

```
module02_cpp_cost/
├── phase01_value_ref_ptr/    传参代价：值 vs 引用 vs 指针，RVO
├── phase02_vtable/           虚函数：vtable 布局，动态派发代价
├── phase03_template/         模板：代码膨胀，实例化机制，SFINAE
├── phase04_exception/        异常：零开销原则，throw 代价量化
├── phase05_move_rvo/         移动语义：右值引用，std::move，NRVO
└── phase06_memory_model/     内存模型：atomic，内存序，spinlock
```

---

## 快速导览

```mermaid
graph TD
    M["module02_cpp_cost"]
    M --> P1["phase01\n值/引用/指针\n传参决策树"]
    M --> P2["phase02\nvtable\n3次间接寻址"]
    M --> P3["phase03\n模板膨胀\nSFINAE"]
    M --> P4["phase04\n零开销异常\nthrow代价"]
    M --> P5["phase05\nmove语义\nNRVO优化"]
    M --> P6["phase06\n内存模型\nx86 TSO"]
```

---

## Phase 概览

### Phase 01 — 值传递、引用传递与指针

**核心问题**：函数参数传值还是传引用？

- `BigObj`（256B）传值：触发拷贝构造，256B 栈数据拷贝
- `BigObj` 传引用：只传 8B 指针，零拷贝
- 引用底层实现 = 隐式指针，汇编与 `const T*` 完全相同
- RVO/NRVO：编译器将返回值直接构造在调用方内存（C++17 强制 RVO）
- SSO（Small String Optimization）：短字符串的 move 和 copy 代价相同

**黄金规则**：
- 基础类型（≤8B）传值
- 大型对象只读传 `const T&`
- 需要存储副本用 sink parameter：`void f(T v) { m = std::move(v); }`
- 不要 `return std::move(local_var)`（阻止 NRVO）

---

### Phase 02 — vtable 与虚函数

**核心问题**：虚函数调用比直接调用慢多少？

- vtable 完整布局：`offset_to_top`、`typeinfo`、虚函数指针×N、两个析构函数
- 虚函数调用 = 3 次间接：读 vptr → 读 vtable 条目 → 间接跳转
- 对象大小：vptr 占 8B，小对象的相对开销高达 300%
- `dynamic_cast`：通过 typeinfo 链表遍历继承树，O(继承深度)
- 虚析构函数：通过 `Base*` delete `Derived` 对象时**必须**有虚析构，否则 UB

**黄金规则**：
- 基类析构函数必须是虚函数
- 考虑用 `final` 帮助编译器去虚化（devirtualize）
- 避免在性能关键路径上高频调用虚函数

---

### Phase 03 — 模板实例化与代码膨胀

**核心问题**：每多用一种类型，代码会增加多少？

- 每种 `T` 生成独立机器码，3 种类型 × 5 个方法 = 15 份实现
- 两阶段编译：定义时检查语法，实例化时检查语义
- SFINAE：替换失败不是错误，是重载决议机制
- 减少膨胀：`extern template`、void* 技巧（类型擦除）
- constexpr vs TMP：值计算用 constexpr，类型计算用模板

**黄金规则**：
- 指针类型统一用 `void*` 底层（所有指针大小相同）
- 跨多个 TU 使用的模板加 `extern template` 声明
- 能用 constexpr 就不用 TMP

---

### Phase 04 — 异常机制与零开销原则

**核心问题**：try/catch 对正常路径有没有代价？

- 基于表的展开（Table-Based）：正常路径零指令开销
- 异常路径代价：堆分配 + 两次栈遍历 + personality routine，约 5-20 µs
- `.gcc_except_table`（LSDA）+ `.eh_frame`（CFI）：只读数据，不影响指令流
- `noexcept`：省略 LSDA 表项，允许 `vector` 优化（用 move 代替 copy）
- 测量结果：正常路径异常≈错误码；抛出路径异常慢 ~1000×

**黄金规则**：
- 析构函数必须 `noexcept`（C++11 默认）
- 移动构造/赋值标 `noexcept`
- 不要用异常做正常流程控制

---

### Phase 05 — 移动语义、RVO 与 NRVO

**核心问题**：移动构造比拷贝构造快多少？

- `std::move` 是纯粹的 cast，零指令，不做任何实际移动
- 移动构造：只拷贝指针（O(1)），拷贝构造：深拷贝数据（O(N)）
- Resource(1000)：移动约 1ns，拷贝约 500ns，**加速约 500×**
- NRVO：单一命名返回变量，直接构造在调用方内存，零开销
- 五法则/零法则：优先用标准库类型组合，让编译器生成正确的特殊成员函数

**黄金规则**：
- `return local_var`，不要 `return std::move(local_var)`
- 移动构造/赋值标 `noexcept`，移动后置空源指针
- 优先 `emplace_back` 而不是 `push_back`

---

### Phase 06 — C++11 内存模型与 atomic

**核心问题**：如何写出正确且高效的多线程代码？

- happens-before：因果关系，是内存模型的核心抽象
- 6 种内存序：relaxed（原子性）→ acquire/release（同步）→ seq_cst（全序）
- x86 TSO：acquire load 和 release store **免费**，只有 seq_cst store 需要 MFENCE
- Spinlock：`test_and_set(acquire)` + `clear(release)` = 正确的互斥
- volatile vs atomic：volatile 只防编译器优化，atomic 才能多线程同步

**黄金规则**：
- 不用 volatile 做线程同步
- 简单计数器用 relaxed
- 发布-消费模式用 release/acquire 对
- 移动构造内的原子操作不需要 seq_cst

---

## 构建与运行

```bash
cd /home/aoi/AWorkSpace/cpp_internals
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)

# 运行所有 phase02 测试
ctest --test-dir build -R "phase0[1-6]" -V

# 或单独运行某个 phase
./build/module02_cpp_cost/phase01_value_ref_ptr/phase01_test
./build/module02_cpp_cost/phase04_exception/phase04_test
# 等等
```

---

## 代价速查表

| 操作 | 典型代价 | 说明 |
|------|---------|------|
| `int` 传值 | 0 | 寄存器传递 |
| 256B struct 传值 | ~40-60 周期 | 拷贝构造 |
| 引用/指针传递 | ~0-1 周期 | LEA 指令 |
| 非虚函数调用 | ~1-3 周期 | 直接 CALL |
| 虚函数调用（缓存热）| ~3-8 周期 | 2次读 + 间接CALL |
| 虚函数调用（缓存冷）| ~20-50 周期 | 缓存缺失 |
| `std::move` | 0 | 纯 cast，零指令 |
| 移动构造（指针）| ~1-2 ns | 拷贝指针 |
| 拷贝构造（1KB data）| ~500 ns | 堆分配 + memcpy |
| 零开销异常（正常路径）| 0 | 无额外指令 |
| throw/catch（简单）| ~5-20 µs | 堆分配+栈遍历 |
| `atomic::load(relaxed)` | ~1 周期 | 普通 MOV |
| `atomic::load(acquire)` | ~1 周期（x86）| 同 relaxed |
| `atomic::store(seq_cst)` | ~10-30 周期 | MOV + MFENCE |
| `mutex::lock/unlock` | ~20-100 ns | 系统调用可能 |

---

## 学习路径建议

```
入门 → Phase 01（传参代价，最直观）
     → Phase 05（move语义，与Phase01互补）
     → Phase 02（vtable，虚函数机制）

进阶 → Phase 04（异常机制，EH表结构）
     → Phase 03（模板，编译期代码生成）
     → Phase 06（内存模型，最难但最重要）

综合 → 结合 module03_memory_cache 理解缓存效果
     → 结合 module04_simd 理解向量化与内存对齐
```

---

## 延伸阅读

- [Itanium C++ ABI](https://itanium-cxx-abi.github.io/cxx-abi/abi.html) — vtable、名字修饰、异常处理的权威规范
- [cppreference: memory_order](https://en.cppreference.com/w/cpp/atomic/memory_order) — 内存序的标准定义
- [Herb Sutter: Atomic Weapons](https://herbsutter.com/2013/02/11/atomic-weapons-the-c-memory-model-and-modern-hardware/) — 内存模型深度讲解
- [Agner Fog: Optimizing C++](https://agner.org/optimize/) — x86 性能优化圣经
- LLVM Clang 文档：LLVM IR 内存模型与 C++ 映射
