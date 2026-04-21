# Phase 04 — 线程同步与 Futex

## 概述

本 Phase 从第一原理出发，用 Linux `futex` 系统调用手写一个完整的互斥锁（Mutex）。核心洞察是：**无竞争时完全在用户态完成，零系统调用**——这正是 futex 高效的原因，也是 pthreads、C++ `std::mutex` 的底层实现基础。

---

## 1. futex 的设计动机

### 1.1 朴素互斥锁的问题

最简单的互斥锁实现：每次 lock/unlock 都调用系统调用（如 semaphore）。

```
问题：无竞争时（99% 的情况），进程根本不需要内核介入！
  每次系统调用约需 100-300 ns
  高并发程序每秒可能调用 lock/unlock 数百万次
  → 大量无谓的用户态/内核态切换开销
```

### 1.2 futex 的解决方案

**Fast Userspace muTEX**（快速用户态互斥量）：

```
无竞争路径（快路径）：
  lock:   CAS(state, 0, 1)  → 成功，直接返回！（用户态，零系统调用）
  unlock: store(state, 0)   → 没有等待者，直接返回！（用户态，零系统调用）

有竞争路径（慢路径）：
  lock:   CAS 失败 → FUTEX_WAIT（陷入内核等待）
  unlock: 有等待者 → FUTEX_WAKE（陷入内核唤醒）
```

---

## 2. 三状态设计

本实现使用三个状态值，这是 Ulrich Drepper 在 glibc 论文中描述的经典设计：

```
state = 0:  未锁定（unlocked）
state = 1:  已锁定，无等待者（locked, no waiters）
state = 2:  已锁定，有等待者（locked, has waiters）
```

**为什么需要第三个状态？**

如果只有 0（unlocked）和 1（locked），则：
- `unlock()` 时不知道是否有等待者，必须总是调用 `FUTEX_WAKE`（即使无人等待也触发系统调用）

引入状态 2 后：
- `unlock()` 只需检查 `state == 1` vs `state == 2` 即可判断是否需要 `FUTEX_WAKE`
- **无竞争的 unlock 也是零系统调用！**

---

## 3. 代码详解

### 3.1 lock() 路径分析

```cpp
void lock() {
    int c = 0;

    // ==================== 快路径 ====================
    // 尝试 CAS: 若 state == 0，改为 1
    // 含义：从"未锁"变为"已锁无等待"
    if (state_.compare_exchange_strong(c, 1,
            std::memory_order_acquire,
            std::memory_order_relaxed)) {
        return;  // 成功！零系统调用，微秒级返回
    }

    // ==================== 慢路径 ====================
    // 到这里说明锁已被持有（state == 1 或 2）
    do {
        // 把状态设为 2（标记"有等待者"）
        // 若 state 已经是 2，或者 CAS 0→2 成功
        if (c == 2 || state_.compare_exchange_strong(c, 2,
                std::memory_order_acquire,
                std::memory_order_relaxed)) {
            // 陷入内核睡眠，等到 state != 2 时被唤醒
            futex(reinterpret_cast<int*>(&state_), FUTEX_WAIT, 2);
            // 醒来后重新检查，可能还需要等
        }
        c = 0;
        // 重新尝试 CAS 0→2（抢锁）
    } while (!state_.compare_exchange_strong(c, 2,
                 std::memory_order_acquire,
                 std::memory_order_relaxed));
}
```

### 3.2 unlock() 路径分析

```cpp
void unlock() {
    // fetch_sub 原子地将 state 减 1，返回旧值
    if (state_.fetch_sub(1, std::memory_order_release) != 1) {
        // 旧值 != 1，说明旧值是 2（有等待者）
        // state 现在是 1（2-1=1），需要改为 0 并唤醒
        state_.store(0, std::memory_order_release);
        futex(reinterpret_cast<int*>(&state_), FUTEX_WAKE, 1);
        // 唤醒一个等待者
    }
    // 旧值 == 1（无等待者），state 现在是 0
    // 直接返回，零系统调用！
}
```

### 3.3 完整状态机

```
状态转换图：

            lock() CAS成功      unlock() state==1
    0 ─────────────────────▶ 1 ──────────────────▶ 0
    ▲                         │                    ▲
    │                         │ 有其他线程等        │
    │                         ▼                    │
    │             lock() CAS失败           unlock() state==2
    │         ┌──────────────────────▶ 2 ─────────────────┘
    │         │                 │
    │         │ FUTEX_WAIT      │ FUTEX_WAKE（被唤醒后
    └─────────┘ 睡眠            │ 重新尝试 CAS 0→2）
             等待者线程
```

---

## 4. FUTEX 系统调用详解

### 4.1 函数原型

```c
long futex(int *uaddr,    // 共享内存地址（内核通过此地址识别同一把锁）
           int op,        // 操作类型（FUTEX_WAIT / FUTEX_WAKE / ...）
           int val,       // 期望值（WAIT: 当前应该是 val 时才睡眠）
           struct timespec *timeout,  // 超时（NULL = 永久等待）
           int *uaddr2,   // 第二地址（FUTEX_REQUEUE 等高级操作使用）
           int val3);     // 第二操作的参数
```

### 4.2 核心操作

**FUTEX_WAIT**：
```
如果 *uaddr == val，则使当前线程睡眠在 uaddr 对应的等待队列上
如果 *uaddr != val（其他线程已改变值），立即返回 EAGAIN

这个"检查后睡眠"的原子性由内核保证，消除了 TOCTOU 竞争！
```

**FUTEX_WAKE**：
```
唤醒最多 val 个睡眠在 uaddr 等待队列上的线程
返回实际唤醒的线程数
```

### 4.3 为什么 FUTEX_WAIT 需要传入 val

```
没有 val 参数的错误实现（存在竞争条件）：
  线程 A: 检测到 state == 2
  线程 B: unlock()，将 state 设为 0，发送 FUTEX_WAKE（无人等待，空唤醒）
  线程 A: 调用 FUTEX_WAIT（此时 state 已经是 0！）
  线程 A: 永久睡眠！（因为没有人会再次 WAKE 它）

有 val 参数的正确实现：
  线程 A: 检测到 state == 2，调用 FUTEX_WAIT(uaddr, 2)
  线程 B: unlock()，将 state 设为 0，发送 FUTEX_WAKE
  内核: 在原子上下文中检查 *uaddr == 2? 不是（已是 0）
  线程 A: FUTEX_WAIT 返回 EAGAIN，重新尝试 CAS 获取锁
```

---

## 5. 内存序（Memory Ordering）

### 5.1 为什么需要内存序

```cpp
// lock 时用 acquire 语义
state_.compare_exchange_strong(c, 1, std::memory_order_acquire, ...);
// 含义：获取锁之后的所有读写，不能被重排到锁的获取之前

// unlock 时用 release 语义
state_.fetch_sub(1, std::memory_order_release);
// 含义：释放锁之前的所有读写，不能被重排到锁的释放之后
```

### 5.2 acquire-release 配对

```
线程 A（持锁）:                    线程 B（等锁）:
  data = 42;   ─── release ───▶  等待 lock acquire 完成
  lock.unlock()                   lock.lock()
                                  read(data)  // 保证看到 42
                                  // 不会看到旧值或 0
```

`acquire-release` 配对形成 happens-before 关系，确保锁保护的数据对下一个获取锁的线程可见。

---

## 6. 性能对比

### 6.1 无竞争场景

```
futex mutex lock/unlock（无竞争）:
  ~ 5-20 ns
  内容：1 个 CAS 原子操作（lock）+ 1 个 fetch_sub（unlock）

pthread_mutex_t（通常基于 futex）:
  ~ 20-50 ns
  额外开销：错误检查、递归检测等功能

spinlock（自旋锁）:
  ~ 3-10 ns
  内容：CAS 循环（无竞争时仅一次 CAS）
  注意：有竞争时会忙等，浪费 CPU
```

### 6.2 有竞争场景

```
futex mutex（有竞争，调用 FUTEX_WAIT）:
  ~ 1-10 µs（进入内核，线程调度）

spinlock（有竞争，忙等）:
  等待期间持续占用 CPU，其他线程无法运行
  适合：持锁时间极短（< 几十个时钟周期）的场景

选择原则：
  锁持有时间 < 2 * 上下文切换时间 → 自旋锁
  锁持有时间 > 2 * 上下文切换时间 → 互斥锁（futex）
  单次系统调用约 100-300 ns，上下文切换约 1-10 µs
```

---

## 7. 条件变量的 futex 实现原理

条件变量（Condition Variable）同样基于 futex：

```cpp
// condvar 内部有一个序号 waiter_count
// wait() 实现：
void wait(FutexMutex& mtx) {
    int seq = waiter_count_.load();
    mtx.unlock();           // 原子性：unlock 和 FUTEX_WAIT 不能有间隙
    futex(&waiter_count_, FUTEX_WAIT, seq);  // 等待 seq 改变
    mtx.lock();
}

// notify_one() 实现：
void notify_one() {
    waiter_count_.fetch_add(1);  // 改变序号
    futex(&waiter_count_, FUTEX_WAKE, 1);  // 唤醒一个等待者
}
```

关键：`unlock()` 和 `FUTEX_WAIT` 必须原子执行，否则会错过唤醒（spurious wakeup 的来源之一）。

---

## 8. 读写锁（RWLock）

读写锁允许多个读者并发，写者独占：

```
state 编码：
  0           = 完全未锁
  -1          = 写锁（独占）
  N > 0       = N 个读锁同时持有
  INT_MIN     = 有写者等待（阻止新读者）

read_lock():
  CAS(state, N, N+1)    // 原子递增读者数
  若有写者等待（state < 0），则等待

write_lock():
  CAS(state, 0, -1)     // 原子地从 0 变为 -1（独占）
  若失败，设置等待标志，调用 FUTEX_WAIT
```

---

## 9. 自旋锁 vs 互斥锁选择指南

```mermaid
flowchart TD
    A[需要互斥保护?] --> B{临界区持有时间?}
    B -->|极短 < 100 ns| C{多核 CPU?}
    B -->|短 100ns-10μs| D[futex 互斥锁]
    B -->|长 > 10μs| E[futex 互斥锁]
    C -->|是| F[自旋锁]
    C -->|否 单核| G[互斥锁<br/>自旋没有意义]

    D --> H{会有线程 sleep?}
    E --> H
    H -->|是| I[必须用互斥锁<br/>自旋持有时 sleep<br/>会饿死其他线程]
    H -->|否| J[两者均可<br/>根据持有时间选择]
```

---

## 10. 常见陷阱

### 陷阱 1：忘记 memory_order_release 导致数据竞争

```cpp
// 错误：store 用了 relaxed，临界区内的写操作可能对外不可见
state_.store(0, std::memory_order_relaxed);  // 错误！
state_.store(0, std::memory_order_release);  // 正确
```

### 陷阱 2：在 futex 地址上用 std::atomic<int>（可能有问题）

`FUTEX_WAIT` 期望 `int*`，而 `std::atomic<int>` 的内存布局虽然通常与 `int` 相同，但 C++ 标准不保证。本实现用 `reinterpret_cast` 转换，在 Linux x86-64 上可以工作，但严格来说是实现定义行为。

### 陷阱 3：lock/unlock 配对失衡

互斥锁必须在同一线程内配对 lock/unlock。从持锁线程的角度：
- 异常传播可能跳过 `unlock()`（应使用 RAII：`lock_guard`）
- 递归加锁会死锁（非递归互斥锁）

---

## 11. 实验与验证

### 实验 1：验证无竞争时零系统调用

```bash
# 编译并用 strace 观察
strace -e trace=futex ./test_futex_no_contention
# 预期：几乎没有 futex 系统调用出现
# 对比：有竞争的版本会有大量 FUTEX_WAIT/FUTEX_WAKE 调用
```

### 实验 2：性能基准测试

```cpp
// 无竞争时 futex mutex vs pthread_mutex_t
FutexMutex m;
auto t1 = now();
for (int i = 0; i < 10000000; i++) { m.lock(); m.unlock(); }
// 典型结果：约 15-30 ns/次
```

### 实验 3：竞争条件测试

```cpp
// 多线程递增共享计数器，验证互斥性
int counter = 0;
FutexMutex m;
auto worker = [&]() {
    for (int i = 0; i < 100000; i++) {
        m.lock();
        ++counter;  // 如果互斥锁正确，最终 counter == N * 100000
        m.unlock();
    }
};
```

---

## 12. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 三状态设计 | 0=未锁, 1=已锁无等待者, 2=已锁有等待者 |
| 快路径零系统调用 | 无竞争时 lock/unlock 仅用原子操作 |
| FUTEX_WAIT 必须传 val | 防止错过唤醒的竞争条件 |
| lock 用 acquire | 确保临界区内操作不重排到锁前 |
| unlock 用 release | 确保临界区内操作对接下来的获取者可见 |
| 慢路径先设状态为 2 | 再睡眠，确保 unlock 不会漏掉等待者 |
| FUTEX_WAKE 在 store(0) 之后 | 先置零再唤醒，被唤醒者能立即获取锁 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase04_thread_sync/test_futex

# 用 strace 观察 futex 调用
strace -e trace=futex ./build/phase04_thread_sync/test_futex 2>&1 | head -50
```
