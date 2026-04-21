# Phase 06 — C++11 内存模型与原子操作

## 目录

1. [为什么需要内存模型](#1-为什么需要内存模型)
2. [Happens-Before 关系](#2-happens-before-关系)
3. [六种内存序详解](#3-六种内存序详解)
4. [原子操作的汇编实现](#4-原子操作的汇编实现)
5. [x86 的 TSO 内存模型](#5-x86-的-tso-内存模型)
6. [Spinlock 的正确实现](#6-spinlock-的正确实现)
7. [volatile vs atomic 的本质区别](#7-volatile-vs-atomic-的本质区别)
8. [数据竞争：未定义行为](#8-数据竞争未定义行为)
9. [CAS（Compare-And-Swap）操作](#9-cascompare-and-swap操作)
10. [实验结果分析](#10-实验结果分析)
11. [常见陷阱](#11-常见陷阱)
12. [总结](#12-总结)

---

## 1. 为什么需要内存模型

### 三层重排序问题

在没有内存模型约束的情况下，程序的执行顺序可能被以下三层机制改变：

```
源码顺序:
  x = 1;      // 写 x
  flag = true; // 设置标志

           ↓ 可能被重排序

编译器重排:
  flag = true; // 编译器认为这两行独立，可以交换
  x = 1;

           ↓ 进一步被重排

CPU 乱序执行:
  CPU 的写缓冲区（store buffer）可能先刷新 flag，后刷新 x

           ↓ 在另一个 CPU 上看到

其他核心观测:
  if (flag) use(x);  // 看到 flag=true，但 x 还是旧值！
```

这在单线程程序中完全没问题（观测者就是自己），但在多线程环境中会导致**数据竞争**和**逻辑错误**。

### C++11 之前的混乱

C++03 标准没有多线程内存模型。不同编译器、不同平台的行为各不相同，代码可移植性极差。C++11 第一次在语言标准层面定义了内存模型，使多线程代码可移植。

---

## 2. Happens-Before 关系

### 定义

操作 A **happens-before** 操作 B，意味着：
- A 的结果对 B 可见
- A 在 B 的"因果"之前发生

Happens-before 是可传递的：若 A hb B，B hb C，则 A hb C。

### Synchronizes-With 关系

两个操作建立 **synchronizes-with** 关系的方式：
- `atomic.store(val, release)` synchronizes-with `atomic.load(acquire)`（当 load 看到 store 写入的值时）
- `mutex.unlock()` synchronizes-with `mutex.lock()`（成功获取锁时）
- `thread.join()` synchronizes-with 被等待线程的最后一条语句

### 形象化示例

```cpp
std::atomic<bool> ready(false);
int data = 0;

// 生产者线程
void producer() {
    data = 42;                              // A
    ready.store(true, memory_order_release); // B（release store）
    // A happens-before B（sequenced-before）
    // B synchronizes-with C（release-acquire 对）
}

// 消费者线程
void consumer() {
    while (!ready.load(memory_order_acquire));  // C（acquire load）
    assert(data == 42);                         // D
    // C happens-before D（sequenced-before）
    // A happens-before D（传递性）
}
```

```mermaid
graph LR
    A["A: data = 42\n(生产者)"] -->|sequenced-before| B
    B["B: ready.store(release)\n(生产者)"] -->|synchronizes-with| C
    C["C: ready.load(acquire)\n(消费者)"] -->|sequenced-before| D
    D["D: use(data)\n(消费者)"]
    A -->|happens-before| D
```

---

## 3. 六种内存序详解

C++11 定义了 6 种 `memory_order`，从弱到强：

### memory_order_relaxed（最弱）

```cpp
x.store(1, memory_order_relaxed);
y.load(memory_order_relaxed);
```

- **保证**：原子性（不会有"撕裂"的读/写）
- **不保证**：任何顺序（其他线程可能以任意顺序观测到这些操作）
- **典型用途**：计数器（只关心最终值，不关心顺序）

```cpp
// 正确使用 relaxed 的场景：
std::atomic<int> hit_count{0};

void record_hit() {
    hit_count.fetch_add(1, memory_order_relaxed);  // 只需原子性，不需要顺序
}
```

### memory_order_consume（已废弃，实践中等于 acquire）

```cpp
x.store(ptr, memory_order_release);
T* p = x.load(memory_order_consume);
// 只保证依赖于 p 的操作不会被重排到 load 之前
// 理论上比 acquire 弱，但大多数编译器实现为 acquire
// C++17 已不推荐使用
```

### memory_order_acquire（读端屏障）

```cpp
x.load(memory_order_acquire);
```

- **保证**：此 load 之后的所有操作，不会被重排到 load 之前
- **配合**：与 `release` store 配对使用，建立 synchronizes-with
- **汇编（x86）**：普通 load 指令（x86 load 自带 acquire 语义！）

```
Acquire 的语义:
  ━━━━━━ acquire load ━━━━━━
  之后的读/写不能移到上方

[之后的操作]   ← 不能重排到上方
```

### memory_order_release（写端屏障）

```cpp
x.store(val, memory_order_release);
```

- **保证**：此 store 之前的所有操作，不会被重排到 store 之后
- **配合**：与 `acquire` load 配对，建立 synchronizes-with
- **汇编（x86）**：普通 store 指令（x86 store 自带 release 语义！）

```
Release 的语义:
[之前的操作]   ← 不能重排到下方
  ━━━━━━ release store ━━━━━━
```

### memory_order_acq_rel（读改写操作）

```cpp
x.fetch_add(1, memory_order_acq_rel);
```

- 同时具有 acquire（读端）和 release（写端）语义
- 用于 read-modify-write 操作（fetch_add、exchange 等）

### memory_order_seq_cst（最强，全局顺序一致）

```cpp
x.store(val, memory_order_seq_cst);
y.load(memory_order_seq_cst);
```

- **保证**：所有 seq_cst 操作有一个全局的、所有线程都认同的全序
- **汇编（x86）**：store 需要 `mfence` 或 `xchg`（额外开销！）
- **默认值**：`std::atomic` 操作的默认内存序就是 seq_cst

### 六种内存序对比表

| memory_order | 对应屏障 | x86 指令 | 强度 | 典型场景 |
|-------------|---------|---------|------|---------|
| relaxed | 无 | MOV | 最弱 | 统计计数 |
| consume | 数据依赖 | MOV | 弱 | （不推荐使用）|
| acquire | 读屏障 | MOV（x86免费！）| 中 | 锁获取，读保护变量 |
| release | 写屏障 | MOV（x86免费！）| 中 | 锁释放，写保护变量 |
| acq_rel | 读写屏障 | MOV/LOCK XADD | 强 | CAS，fetch_add |
| seq_cst | 全屏障 | MFENCE / XCHG | 最强 | 默认，最保守 |

---

## 4. 原子操作的汇编实现

### store 操作

```cpp
std::atomic<int> x{0};

// relaxed store
x.store(42, memory_order_relaxed);
// x86 汇编: mov DWORD PTR [x], 42

// release store
x.store(42, memory_order_release);
// x86 汇编: mov DWORD PTR [x], 42
// x86 TSO 下 release store 和 relaxed store 完全相同！

// seq_cst store
x.store(42, memory_order_seq_cst);
// x86 汇编（GCC 选择）:
//   mov DWORD PTR [x], 42
//   mfence
// 或:
//   xchg DWORD PTR [x], eax   (xchg 隐含 LOCK 前缀)
```

### load 操作

```cpp
// relaxed load
int v = x.load(memory_order_relaxed);
// x86 汇编: mov eax, DWORD PTR [x]

// acquire load
int v = x.load(memory_order_acquire);
// x86 汇编: mov eax, DWORD PTR [x]
// x86 TSO 下 acquire load 和 relaxed load 完全相同！
```

### compare-and-swap（CAS）操作

```cpp
int expected = 10;
bool ok = x.compare_exchange_strong(expected, 20);

// x86 汇编:
//   mov  eax, 10             ; eax = expected
//   lock cmpxchg [x], 20     ; 原子地: if [x]==eax, [x]=20; else eax=[x]
//   sete al                  ; ok = (上次 cmpxchg 成功了吗？)
```

`LOCK CMPXCHG` 是 x86 上实现无锁算法的基础指令，具有以下保证：
- 原子性：读-比较-写不可被中断
- 顺序性：隐含 full memory barrier

### fetch-and-add 操作

```cpp
x.fetch_add(1, memory_order_acq_rel);

// x86 汇编:
//   lock xadd DWORD PTR [x], 1
// lock xadd: 原子地 [x] += 1，返回旧值
```

---

## 5. x86 的 TSO 内存模型

### TSO = Total Store Order

x86 处理器实现了 TSO（Total Store Order）内存模型，比 C++ 内存模型中的 relaxed 强，但比 seq_cst 弱：

```
x86 TSO 的保证：
  ✓ Store-Store 顺序：写操作按程序顺序对其他核可见
  ✓ Load-Load 顺序：读操作按程序顺序执行
  ✓ Load-Store 顺序：load 后的 store 不会被重排到 load 之前
  ✗ Store-Load 顺序：store 后的 load 可能被重排（写缓冲区！）

这意味着在 x86 上：
  - Acquire load = 普通 load（TSO 已保证 load-load 顺序）
  - Release store = 普通 store（TSO 已保证 store-store 顺序）
  - 只有 seq_cst 需要额外的 MFENCE（防止 store-load 重排）
```

### x86 TSO 与其他架构的对比

```
内存模型强度（从弱到强）:
  ARM/POWER (弱序, weakly ordered):
    ├ 需要 dmb/sync 指令实现 acquire 和 release
    └ 几乎所有重排都可能发生

  RISC-V (弱序，可配置):
    └ 需要 fence.r/fence.w/fence.rw

  x86/x86-64 (TSO, 较强序):
    ├ Acquire/Release 免费（普通指令已包含）
    └ 只有 seq_cst 需要额外 MFENCE

  IBM Z (强顺序):
    └ 最接近 seq_cst，几乎不需要屏障
```

### 为何 x86 不需要 acquire/release 屏障

```
x86 CPU 内部结构（简化）:
  ┌──────────────────────────────────────┐
  │ CPU Core                             │
  │   ┌─────────────────┐               │
  │   │ 执行引擎（乱序）  │               │
  │   └────────┬────────┘               │
  │            │                         │
  │   ┌────────▼────────┐               │
  │   │ Store Buffer     │  ← 写缓冲区   │
  │   │ [addr=x, val=1] │               │
  │   └────────┬────────┘               │
  └────────────┼──────────────────────── ┘
               │ 按顺序刷新到 L3/内存
               ▼
            L1/L2/L3 Cache
```

x86 的 Store Buffer 按 FIFO 顺序刷新，因此：
- 同一核心的写操作对其他核心以程序顺序可见（store-store 顺序自然保持）
- 同一核心的读操作可以"看穿"自己的 Store Buffer（load 不会被 store 阻塞）

唯一的重排：一个核心的 store 还在 Store Buffer 中，另一个核心的 load 先发生了（store-load 重排）。MFENCE 会清空 Store Buffer，防止这种重排。

---

## 6. Spinlock 的正确实现

### 本实验的 Spinlock 实现

```cpp
class Spinlock {
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
public:
    void lock() {
        // test_and_set: 原子地将 flag 设为 true，返回旧值
        // true: 已被他人持有，继续自旋
        // false: 成功获取锁
        while (flag_.test_and_set(std::memory_order_acquire)) {
            // spin
        }
    }

    void unlock() {
        flag_.clear(std::memory_order_release);
    }
};
```

### 汇编实现

```nasm
; lock() 的汇编（x86-64）:
spinlock_lock:
.retry:
    mov     al, 1                       ; al = true（要设置的值）
    lock xchg BYTE PTR [flag_], al      ; 原子交换：[flag_] ↔ al
    test    al, al                      ; 检查旧值
    jnz     .retry                      ; 旧值 = true → 锁被占用，重试
    ret

; unlock() 的汇编（x86-64）:
spinlock_unlock:
    mov BYTE PTR [flag_], 0             ; 普通 store（x86 store 自带 release 语义）
    ret
```

注意：
- `lock()` 使用 `LOCK XCHG`（自带 full barrier，相当于 seq_cst）
- `unlock()` 只需要普通 `MOV`（x86 store 已有 release 语义）

### 为什么 memory_order_acquire 用于 lock

```
lock() 的 acquire 语义保证：
  ┌────────────────────────────────────────┐
  │ [其他线程在 unlock 前的所有写操作]       │
  │   release store (unlock)               │
  │   ~~~synchronizes-with~~~              │
  │   acquire (test_and_set 成功)          │
  │ [当前线程的临界区代码]  ←── 不能移到上方 │
  └────────────────────────────────────────┘
```

如果 lock 使用 relaxed，临界区中的读操作可能在 acquire 之前被重排，看到锁被持有前的旧数据。

### 改进的 Spinlock（减少缓存一致性流量）

```cpp
class SpinlockOptimized {
    std::atomic<bool> flag_{false};
public:
    void lock() {
        for (;;) {
            // 先用 relaxed load 轮询（不产生写操作，减少 cache coherence 流量）
            if (!flag_.load(memory_order_relaxed)) {
                // 尝试用 CAS 获取锁
                bool expected = false;
                if (flag_.compare_exchange_weak(expected, true,
                                                memory_order_acquire,
                                                memory_order_relaxed)) {
                    return;  // 成功
                }
            }
            // 加入 PAUSE 指令（减少超线程争用，节省电力）
            __builtin_ia32_pause();
        }
    }

    void unlock() {
        flag_.store(false, memory_order_release);
    }
};
```

---

## 7. volatile vs atomic 的本质区别

这是 C++ 中最常见的混淆之一。

### volatile 的含义

`volatile` 告诉**编译器**：
- 不要优化掉对这个变量的读/写（可能有副作用，如内存映射 I/O）
- 每次访问都生成实际的 load/store 指令

`volatile` **不提供**：
- 原子性（64 位变量可能被分为两次 32 位操作）
- 内存序（编译器不会添加任何屏障）
- 多线程可见性（CPU 的乱序执行仍然不受约束）

### atomic 的含义

`std::atomic<T>` 提供：
- 原子性：读/写操作不可被中断（即使在多核上）
- 内存序：通过 `memory_order` 参数控制
- 无数据竞争：多线程读写 atomic 变量不是 UB

### 对比示例

```cpp
volatile int v = 0;
std::atomic<int> a{0};

// 多线程场景：
// 线程 1: v = 1; / a.store(1, release);
// 线程 2: if (v) {...} / if (a.load(acquire)) {...}

// volatile v:
//   - 编译器不会优化掉读，但 CPU 可以乱序执行
//   - 其他线程可能永远看不到 v=1（不是原子性问题，而是顺序问题）
//   - 如果 int 是 64 位且跨越了缓存行，可能产生撕裂读

// atomic a:
//   - 编译器和 CPU 都保证操作的原子性和顺序
//   - store(release) 与 load(acquire) 建立 synchronizes-with
//   - 完全正确的多线程通信
```

### volatile 的合法用途

```cpp
// 1. 内存映射 I/O（不是多线程，而是防止编译器优化掉对硬件寄存器的访问）
volatile uint32_t* gpio_register = (volatile uint32_t*)0x40021000;
*gpio_register = 0x01;  // 不能被优化掉！

// 2. 信号处理程序中的标志（signal handler 中无法使用 atomic）
volatile sig_atomic_t signal_received = 0;
void signal_handler(int sig) { signal_received = 1; }

// 3. setjmp/longjmp 跨越的变量（防止变量被寄存器缓存）
volatile int x = 0;
if (setjmp(buf) == 0) { x = 42; }
else { use(x); }  // 如果 x 不是 volatile，可能读到旧值

// 不应使用 volatile 的场景：多线程同步（用 atomic！）
```

### 汇编级别的差异

```cpp
// volatile int i = 0; i++;
// 汇编:
//   mov eax, DWORD PTR [i]  ; load（因为 volatile，不能缓存）
//   add eax, 1
//   mov DWORD PTR [i], eax  ; store
// 问题：load 和 store 之间不是原子的！

// std::atomic<int> a{0}; a.fetch_add(1);
// 汇编:
//   lock add DWORD PTR [a], 1
// lock 前缀保证原子性：load-modify-store 作为单一原子操作
```

---

## 8. 数据竞争：未定义行为

### 什么是数据竞争

数据竞争（Data Race）定义：

> 两个线程同时访问同一内存位置，至少一个是写操作，且没有任何同步。

数据竞争是**未定义行为（Undefined Behavior）**，编译器和 CPU 可以对其做任何假设。

```cpp
// 数据竞争示例（UB！）
int shared = 0;

void thread1() { shared++; }   // 读-修改-写，不原子
void thread2() { shared++; }   // 同上

// 可能的结果：
// 1. 最终值为 2（正确）
// 2. 最终值为 1（两次"读到 0，写入 1"）
// 3. 程序崩溃（撕裂写，内存损坏）
// 4. 编译器优化后产生完全不可预料的结果
```

### 编译器如何利用"无数据竞争"假设

```cpp
// 编译器可能对此代码进行的"激进"优化：
void process(int* p) {
    if (*p == 5) {
        // 编译器假设：如果这里没有数据竞争，
        // 那么 *p 在这两次读之间不会变化
        do_something();
        if (*p == 5) {  // 编译器可能直接替换为 if (true)！
            take_action();
        }
    }
}
// 如果另一线程可以修改 *p，这个优化是错误的
// 但编译器不知道（也不需要知道）——你告诉了它"无数据竞争"
```

### 修复数据竞争的方法

| 方法 | 适用场景 | 代价 |
|------|---------|------|
| `std::mutex` + `lock_guard` | 复杂临界区 | 锁开销（可能上百ns）|
| `std::atomic<T>` | 简单操作（+1、标志位）| 少量指令（几ns）|
| 无锁数据结构 | 高性能场景 | 实现复杂 |
| Thread-local storage | 无共享设计 | 无同步开销 |

---

## 9. CAS（Compare-And-Swap）操作

### CAS 的语义

```cpp
// compare_exchange_strong 的语义：
bool compare_exchange_strong(T& expected, T desired,
                             memory_order success,
                             memory_order failure) {
    if (*this == expected) {
        *this = desired;    // 原子地更新
        return true;
    } else {
        expected = *this;   // 将 expected 更新为实际值（!）
        return false;
    }
    // 以上整个序列是原子的
}
```

### compare_exchange_strong vs compare_exchange_weak

```cpp
std::atomic<int> x{10};
int expected = 10;

// strong：保证如果 expected 匹配，一定成功
bool ok = x.compare_exchange_strong(expected, 20);

// weak：允许"伪失败"（spurious failure），但在某些 CPU 上更高效
// 通常用在循环中
do {
    expected = x.load(memory_order_relaxed);
} while (!x.compare_exchange_weak(expected, expected + 1,
                                   memory_order_acq_rel,
                                   memory_order_relaxed));
```

### 实验中的 CAS 测试

```cpp
TEST(MemoryModel, CompareExchange) {
    std::atomic<int> x{10};

    int expected = 10;
    bool ok = x.compare_exchange_strong(expected, 20);
    EXPECT_TRUE(ok);        // 10 == 10，成功，x 变成 20
    EXPECT_EQ(x.load(), 20);

    expected = 10;  // 用错误的 expected
    bool fail = x.compare_exchange_strong(expected, 99);
    EXPECT_FALSE(fail);      // 10 != 20，失败
    EXPECT_EQ(expected, 20); // expected 被更新为 x 的实际值！
    EXPECT_EQ(x.load(), 20); // x 未改变
}
```

### 用 CAS 实现无锁计数器

```cpp
// 无锁自增（使用 CAS 循环）
void atomic_increment(std::atomic<int>& counter) {
    int old = counter.load(memory_order_relaxed);
    while (!counter.compare_exchange_weak(old, old + 1,
                                          memory_order_relaxed,
                                          memory_order_relaxed)) {
        // old 被自动更新为最新值，继续重试
    }
}

// 等价但更简单：
counter.fetch_add(1, memory_order_relaxed);
// x86: lock add [counter], 1（单条指令）
```

---

## 10. 实验结果分析

### SpinlockCorrectness 测试

```cpp
TEST(MemoryModel, SpinlockCorrectness) {
    Spinlock lock;
    int counter = 0;
    const int THREADS = 4;
    const int ITERS   = 100000;

    // 4个线程，各自执行 10万次 counter++（在锁保护下）
    // 预期最终值: 4 * 100000 = 400000
    EXPECT_EQ(counter, THREADS * ITERS);
}
```

如果 Spinlock 实现正确（acquire/release 内存序），counter 必然等于 400000：

- **没有内存序**（relaxed）：counter 可能小于 400000（更新丢失，数据竞争）
- **acquire lock + release unlock**：临界区中的 `counter++` 是互斥的，结果正确

### MemoryOrderDemo 测试

```cpp
TEST(MemoryModel, MemoryOrderDemo) {
    std::atomic<int> x{0};
    demo_relaxed(x, 1);   // mov [x], 1
    EXPECT_EQ(x.load(), 1);
    demo_release(x, 2);   // mov [x], 2（x86 上与 relaxed 相同）
    EXPECT_EQ(x.load(), 2);
    demo_seq_cst(x, 3);   // mov [x], 3 + mfence（或 xchg [x], 3）
    EXPECT_EQ(x.load(), 3);
}
```

这个测试演示了三种内存序在单线程下的行为（结果相同），但在汇编层面生成不同的指令。

---

## 11. 常见陷阱

### 陷阱一：双重检查锁定（DCL）的正确实现

```cpp
// 错误：没有内存序保证（C++03 风格）
MyClass* GetInstance() {
    if (instance == nullptr) {          // 检查 1
        std::lock_guard<std::mutex> lk(mtx);
        if (instance == nullptr) {      // 检查 2
            instance = new MyClass();   // 创建
        }
    }
    return instance;
}
// 问题：instance 的写操作和读操作没有同步，可能看到半初始化的对象

// 正确（C++11）：
std::atomic<MyClass*> instance{nullptr};
std::mutex mtx;

MyClass* GetInstance() {
    MyClass* p = instance.load(memory_order_acquire);  // acquire load
    if (p == nullptr) {
        std::lock_guard<std::mutex> lk(mtx);
        p = instance.load(memory_order_relaxed);
        if (p == nullptr) {
            p = new MyClass();
            instance.store(p, memory_order_release);    // release store
        }
    }
    return p;
}

// 最简单正确的写法（C++11，magic static）：
MyClass* GetInstance() {
    static MyClass instance;  // C++11 保证线程安全的静态局部变量初始化
    return &instance;
}
```

### 陷阱二：误以为 volatile 能保证多线程正确性

```cpp
volatile bool flag = false;

// 线程 1:
data = 42;
flag = true;  // volatile 不是 release！CPU 可以乱序

// 线程 2:
while (!flag);
use(data);  // 可能看到 data 的旧值！

// 正确方法：
std::atomic<bool> flag{false};
// 线程 1: data = 42; flag.store(true, memory_order_release);
// 线程 2: while (!flag.load(memory_order_acquire)); use(data);
```

### 陷阱三：过度使用 seq_cst

```cpp
// 习惯性地使用默认（seq_cst），代价比必要的高
std::atomic<int> x{0}, y{0};

void thread1() {
    x.store(1);        // seq_cst store: MFENCE
    y.store(1);        // seq_cst store: MFENCE
}

void thread2() {
    while (!y.load()); // seq_cst load
    assert(x.load());  // seq_cst load
}

// 只需要 release/acquire 就够了：
void thread1_opt() {
    x.store(1, memory_order_relaxed);    // 普通 MOV
    y.store(1, memory_order_release);    // 普通 MOV（x86）
}

void thread2_opt() {
    while (!y.load(memory_order_acquire));  // 普通 MOV（x86）
    assert(x.load(memory_order_relaxed));   // 普通 MOV
}
```

### 陷阱四：ABA 问题

```cpp
// 无锁栈的 ABA 问题：
// 初始状态: top -> A -> B -> C
// 线程 1 准备 CAS: expected=A, new=B（弹出 A）
// 线程 2 弹出 A 和 B，再压入 A: top -> A -> C
// 线程 1 的 CAS 成功（expected 还是 A），但 A 的 next 可能已指向 C
// 逻辑错误！

// 解决：使用版本号（tagged pointer）
struct TaggedPtr {
    void* ptr;
    uint64_t tag;  // 每次操作递增
};
std::atomic<TaggedPtr> top;
// CAS 时比较 ptr 和 tag，tag 不同则失败，避免 ABA
```

---

## 12. 总结

### 内存序选择决策树

```mermaid
flowchart TD
    A[需要原子操作] --> B{需要跨线程\n的顺序保证?}
    B -- 否 --> C["memory_order_relaxed\n只保证原子性（计数器等）"]
    B -- 是 --> D{是读还是写?}
    D -- 读 --> E["memory_order_acquire\n之后的操作不会移到前面"]
    D -- 写 --> F["memory_order_release\n之前的操作不会移到后面"]
    D -- 读-修改-写 --> G["memory_order_acq_rel\nacquire + release"]
    G --> H{是否需要全局顺序?}
    H -- 是 --> I["memory_order_seq_cst\n最强，有额外开销"]
    H -- 否 --> G
```

### x86 上实际生成的指令

| C++ 操作 | memory_order | x86 指令 | 额外代价 |
|---------|-------------|---------|---------|
| `load` | relaxed, acquire | MOV | 0 |
| `load` | seq_cst | MOV | 0 |
| `store` | relaxed, release | MOV | 0 |
| `store` | seq_cst | MOV + MFENCE | 高 |
| `fetch_add` | relaxed..acq_rel | LOCK XADD | 中 |
| `fetch_add` | seq_cst | LOCK XADD | 中 |
| `compare_exchange` | 任意 | LOCK CMPXCHG | 中 |

**x86 特例**：在 x86 上，acquire load 和 release store 与 relaxed 代价相同（TSO 免费提供）。只有 seq_cst store 需要额外的 MFENCE。

### 黄金规则

1. **不要用 volatile 做多线程同步**，用 `std::atomic`
2. **移动构造/赋值中用 acquire/release**（spinlock 模式）
3. **简单计数器用 relaxed**（没有顺序依赖时）
4. **发布-消费模式用 release/acquire 对**（生产者/消费者）
5. **需要全局顺序时才用 seq_cst**（通常只有极少数场景）
6. **析构函数不应访问 atomic 之外的共享状态**（生命周期管理）

---

## 附录：调试和验证命令

```bash
# 查看不同 memory_order 生成的汇编
g++ -O2 -S -masm=intel phase06_memory_model/test.cpp -o /tmp/phase06.s
grep -A 5 "demo_relaxed\|demo_release\|demo_seq_cst" /tmp/phase06.s
# 观察 relaxed 和 release 是否生成相同指令（x86 上是的）
# 观察 seq_cst 是否有 mfence 或 xchg

# 用 ThreadSanitizer 检测数据竞争
g++ -fsanitize=thread -g phase06_memory_model/test.cpp -o test_tsan -lgtest -lpthread
./test_tsan
# TSan 会报告所有数据竞争

# 运行 Spinlock 正确性测试
./phase06_test --gtest_filter=MemoryModel.SpinlockCorrectness
# 多次运行，确保结果始终为 400000

# 查看 lock 指令的使用
objdump -d phase06_test | grep -i "lock"
# 应该看到 lock xchg 或 lock cmpxchg 等指令
```
