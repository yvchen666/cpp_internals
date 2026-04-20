# Phase 04 — False Sharing

## 一、什么是 False Sharing？

两个变量**逻辑独立**，但恰好落在同一个 64 字节 cache line 上。
当两个 CPU 核分别修改这两个变量时，会触发 MESI 协议的缓存一致性流量，
导致大量不必要的 cache line 失效，即使两者根本没有共享数据。

```
Cache Line 64 bytes:
┌─────────────────────────────┬─────────────────────────────┐
│  counter[0]  (4 bytes)      │  counter[1]  (4 bytes)      │ ...
│  Core 0 写它                 │  Core 1 写它                │
└─────────────────────────────┴─────────────────────────────┘
        同一个 cache line ↑
```

Core 0 修改 counter[0] → 这个 cache line 变为 Modified
Core 1 想修改 counter[1] → 必须先获取 cache line 的独占权
→ 触发 Core 0 写回 → Core 1 获取 → 修改 counter[1]
→ Core 0 又想修改 → 再次触发 ... 乒乓效应！

---

## 二、MESI 协议状态转换

```mermaid
stateDiagram-v2
    [*] --> Invalid
    Invalid --> Exclusive: 本核读（内存读）
    Invalid --> Shared: 本核读（其他核也有）
    Exclusive --> Modified: 本核写
    Shared --> Invalid: 其他核写
    Shared --> Modified: 本核写（先通知其他核 Invalid）
    Modified --> Invalid: 其他核读（先写回内存）
    Modified --> Shared: 其他核读（降级）
    Exclusive --> Shared: 其他核读
```

**False Sharing 的代价**：每次 Modified→Invalid 转换都需要 core-to-core 通信，
延迟约 40-100 ns，等同于一次 L3 miss。

---

## 三、解决方案：Cache Line Padding

```cpp
// 有问题的版本
struct Counter {
    int value;   // 4 bytes
};
Counter counters[NTHREADS];  // 相邻 Counter 在同一 cache line！

// 修复：用 alignas(64) 强制每个 counter 独占一个 cache line
struct alignas(64) PaddedCounter {
    int value;
    char pad[60];  // 或者用 alignas(64) 让编译器处理
};
```

汇编视角：`alignas(64)` 只是告诉链接器这个结构的起始地址要对齐到 64 字节。
对生成的指令没有影响，但彻底消除了 false sharing。

---

## 四、验证方法

```bash
perf stat -e cache-misses,cache-references ./false_sharing

# False sharing 严重时，你会看到：
# cache-misses 高（即使每个线程只访问自己的数据）
# CPU利用率低（线程大量等待 cache line 所有权）
```

---

## 五、运行实验

```bash
./phase04_false_sharing/false_sharing_bench
```

预期输出：
```
=== False Sharing Benchmark (4 threads, 100M iterations each) ===
Packed   counters: 2340 ms  (false sharing occurs!)
Padded   counters:  185 ms  (each counter in own cache line)
Speedup: 12.6x

Cache line size: 64 bytes
Packed  counter size: 4 bytes  -> 16 counters per cache line
Padded  counter size: 64 bytes -> 1 counter per cache line
```
