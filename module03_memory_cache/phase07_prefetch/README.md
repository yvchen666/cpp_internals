# Phase 07 — 软件预取（Prefetch）

## 一、硬件预取 vs 软件预取

**硬件预取器（Hardware Prefetcher）**：CPU 自动检测访问模式，提前将数据载入缓存。
- 对**规律性**访问（顺序、固定步长）非常有效
- 对**不规律**访问（链表、树、随机跳跃）无能为力

**软件预取（Software Prefetch）**：程序员显式告诉 CPU "我将要访问这个地址"。
- 在访问地址 N+K 之前，先发出 `prefetch(addr_of_N+K)`
- CPU 在后台异步加载，不阻塞当前执行
- 如果预取时机合适，访问到来时数据已在 L1/L2

---

## 二、`__builtin_prefetch` 参数

```cpp
__builtin_prefetch(const void* addr, int rw, int locality);
```

| 参数 | 值 | 含义 |
|------|----|------|
| `rw` | 0 | 预取用于读（默认） |
| `rw` | 1 | 预取用于写（会加载并标记为 Modified） |
| `locality` | 0 | 用后立即淘汰（NTA，non-temporal）|
| `locality` | 1 | L3 驻留 |
| `locality` | 2 | L2 驻留 |
| `locality` | 3 | L1 驻留（默认，最高优先级）|

对应 x86 指令：
```asm
prefetcht0  [addr]   ; locality=3, 载入到 L1/L2/L3
prefetcht1  [addr]   ; locality=2, 载入到 L2/L3
prefetcht2  [addr]   ; locality=1, 载入到 L3
prefetchnta [addr]   ; locality=0, 非临时，绕过 L2/L3
```

---

## 三、链表遍历的预取技巧

链表是硬件预取器的噩梦——下一个节点的地址在当前节点的数据里，
必须先读完当前节点才知道下一个地址。

**解决方案**：提前若干步（lookahead）预取：

```cpp
// 无预取：每次 next 指针跟随都是 cache miss
Node* p = head;
while (p) {
    process(p->value);
    p = p->next;
}

// 有预取：提前 PREFETCH_DISTANCE 步预取
Node* p = head;
Node* prefetch_p = head;
// 先让 prefetch_p 跑 PREFETCH_DISTANCE 步
for (int i = 0; i < PREFETCH_DISTANCE && prefetch_p; i++)
    prefetch_p = prefetch_p->next;

while (p) {
    if (prefetch_p) {
        __builtin_prefetch(prefetch_p, 0, 1);
        prefetch_p = prefetch_p->next;
    }
    process(p->value);
    p = p->next;
}
```

**PREFETCH_DISTANCE 的选择**：= 内存延迟（cycles）/ 处理一个节点的时间（cycles）
例如 DRAM 延迟 200 cycles，处理 5 cycles → PREFETCH_DISTANCE = 40。

---

## 四、何时预取有效？

| 场景 | 效果 |
|------|------|
| 链表遍历（节点分散）| 显著提升（2-4x）|
| 树遍历（BFS 层序）| 有效（prefetch 下层节点）|
| 顺序数组访问 | 无效（硬件预取已足够）|
| 随机内存访问（无规律）| 难以预测 lookahead，效果有限 |

---

## 五、运行实验

```bash
./phase07_prefetch/prefetch_demo
```

预期输出：
```
=== Linked List Traversal Benchmark (N=1000000 nodes) ===
Without prefetch: 85.3 ms
With    prefetch: 28.7 ms  (PREFETCH_DISTANCE=20)
Speedup: 2.97x

Note: nodes allocated randomly (simulating heap fragmentation)
Hardware prefetcher cannot predict pointer-chasing patterns.
```
