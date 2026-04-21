# Phase 02 — 基于 mmap 的内存分配器

## 概述

本 Phase 实现一个完整的用户态内存分配器，底层使用 `mmap` 系统调用从操作系统获取内存，上层用**空闲链表（freelist）**管理已申请的内存块，支持 first-fit 分配策略、块分割和块回收。这是理解 glibc `malloc` 实现原理的基础。

---

## 1. mmap 系统调用详解

### 1.1 函数原型

```c
void *mmap(void  *addr,   // 期望映射的地址（通常为 NULL，由内核决定）
           size_t length, // 映射长度（必须 > 0，内核按页对齐）
           int    prot,   // 内存保护标志
           int    flags,  // 映射类型标志
           int    fd,     // 文件描述符（匿名映射为 -1）
           off_t  offset  // 文件偏移（匿名映射为 0）
          );
// 返回: 映射地址，失败返回 MAP_FAILED ((void*)-1)
```

### 1.2 prot 标志（内存保护）

| 标志 | 值 | 含义 |
|------|-----|------|
| `PROT_NONE` | 0x0 | 页面不可访问（触发 SIGSEGV） |
| `PROT_READ` | 0x1 | 页面可读 |
| `PROT_WRITE` | 0x2 | 页面可写 |
| `PROT_EXEC` | 0x4 | 页面可执行（JIT 代码需要此标志） |

常见组合：`PROT_READ|PROT_WRITE`（普通内存），`PROT_READ|PROT_EXEC`（JIT 代码）

### 1.3 flags 标志（映射类型）

| 标志 | 含义 |
|------|------|
| `MAP_PRIVATE` | 私有映射，写时复制（COW），修改不反映到文件或其他进程 |
| `MAP_SHARED` | 共享映射，修改反映到文件和所有映射该文件的进程 |
| `MAP_ANONYMOUS` | 匿名映射（不关联文件，内容初始化为 0） |
| `MAP_FIXED` | 强制映射到指定地址（若地址已被占用则覆盖，危险！） |
| `MAP_POPULATE` | 预分配物理页（避免后续缺页中断） |
| `MAP_HUGETLB` | 使用大页（2MB/1GB）减少 TLB 压力 |

**匿名私有映射（分配器常用）：**
```c
void* mem = mmap(NULL, size,
                 PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS,
                 -1, 0);
```

---

## 2. 虚拟内存与物理内存的关系

### 2.1 页表机制

`mmap` 调用成功后，**只分配了虚拟地址空间**，并不立即分配物理内存。只有当程序真正访问（读或写）某个页面时，才会触发**缺页中断**（Page Fault），内核才为该页分配物理页帧并建立映射。

```
虚拟地址空间                    物理内存
┌──────────────┐               ┌──────────────┐
│   0x7f00000  │───映射───────▶│  物理页 #1234 │ ← 已访问，已分配
│   0x7f01000  │───映射───────▶│  物理页 #5678 │ ← 已访问，已分配
│   0x7f02000  │   （未访问）   │  ...          │ ← 虚拟页存在，无物理页
│   0x7f03000  │   （未访问）   │              │
└──────────────┘               └──────────────┘

4MB mmap → 立即返回       只有被访问的页才实际占用物理内存
           虚拟地址        （按需分配 = demand paging）
```

### 2.2 sbrk vs mmap

历史上 `malloc` 使用 `sbrk`/`brk` 调整数据段大小：

| 特性 | `sbrk`/`brk` | `mmap` |
|------|-------------|--------|
| 粒度 | 连续扩展数据段 | 任意位置映射 |
| 归还内存 | 只能缩减末尾 | `munmap` 任意归还 |
| 碎片 | 尾部碎片积累 | 可精确归还 |
| 线程安全 | 需要加锁 | 每次独立 |
| 适用场景 | 小对象（glibc 仍用） | 大对象（> 128KB） |

现代 glibc `malloc`（ptmalloc）：
- 小对象（< 128KB）：用 `brk` 管理的 arena
- 大对象（>= 128KB）：直接用 `mmap`，`free` 时立即 `munmap`

---

## 3. 分配器设计

### 3.1 内存块结构

每个分配块在头部存储元数据：

```
内存布局（单个块）：

  ┌──────────────────────────────────────┐
  │  FreeBlock header（16 字节）          │
  │  ├─ size_t  size   (8 bytes)         │ ← 块的总大小（含 header）
  │  └─ FreeBlock* next (8 bytes)        │ ← 空闲链表的下一个节点
  ├──────────────────────────────────────┤
  │  用户数据区                           │ ← allocate() 返回此地址
  │  (size - sizeof(FreeBlock) 字节)     │
  └──────────────────────────────────────┘

  用户指针 = 块起始地址 + sizeof(FreeBlock)
  块起始地址 = 用户指针 - sizeof(FreeBlock)
```

### 3.2 空闲链表结构

```
free_list_ ──▶ [block A: 4MB] ──▶ [block B: 512KB] ──▶ nullptr
               size=4194304        size=524288
               (刚 grow() 的大块)  (回收的小块)

allocate() 从链表头开始 first-fit 搜索
deallocate() 把块插回链表头（O(1)）
```

### 3.3 allocate() 流程

```mermaid
flowchart TD
    A[allocate(n)] --> B[对齐到 8 字节<br/>n = align8(n + sizeof header)]
    B --> C{遍历 free_list_}
    C -->|找到 cur->size >= n| D{是否可以分割?<br/>cur->size >= n + header + 8}
    D -->|可以分割| E[分割: remainder = cur + n<br/>remainder->size = cur->size - n<br/>从链表替换 cur 为 remainder]
    D -->|不分割| F[从链表移除 cur]
    E --> G[返回 cur + sizeof_header]
    F --> G
    C -->|链表为空或找不到| H[grow(): mmap 4MB]
    H --> I{mmap 成功?}
    I -->|是| J[新块加入 free_list_ 头部<br/>递归 allocate()]
    I -->|否| K[返回 nullptr]
```

### 3.4 分块策略详解

```cpp
// 分割条件：剩余空间必须能容纳一个最小可用块
if (cur->size >= n + sizeof(FreeBlock) + 8) {
    // 分割：把大块切成 [用户需要的n字节] + [余下的块]
    FreeBlock* remainder = (FreeBlock*)((char*)cur + n);
    remainder->size = cur->size - n;
    remainder->next = cur->next;
    *prev = remainder;  // 链表中用 remainder 替换 cur
    cur->size = n;
} else {
    // 不分割：整块给出（避免产生太小的碎片）
    *prev = cur->next;
}
```

---

## 4. 分配策略对比

### 4.1 First-Fit（本实现）

从链表头开始，找到**第一个足够大**的块：

```
链表: [8KB] -> [2KB] -> [16KB] -> [4KB]
请求: 3KB
找到: [8KB]（第一个满足的块），返回，剩余 5KB

优点: 速度快（O(n) 但实际较快）
缺点: 链表头附近容易产生碎片
```

### 4.2 Best-Fit

找到**最小的足够大**的块：

```
链表: [8KB] -> [2KB] -> [16KB] -> [4KB]
请求: 3KB
找到: [4KB]（最接近需求的块）

优点: 减少碎片
缺点: 需要遍历整个链表，速度较慢
```

### 4.3 Buddy 分配器

将内存按 2 的幂次分割，分配后保留"伙伴（buddy）"信息，释放时合并伙伴：

```
初始: [64KB]
分配 8KB: [8KB(used)] [8KB(buddy)] [16KB] [32KB]
释放 8KB: 查找伙伴 [8KB] 在空闲中? 是 → 合并 → [16KB] → 继续合并 → [64KB]

优点: 合并快速（O(log n)），内部碎片少
缺点: 外部碎片（只能分配 2^n 大小）
用途: Linux 内核页分配器（buddy system）
```

---

## 5. 内存对齐

### 5.1 为什么需要对齐

```cpp
static size_t align8(size_t n) { return (n + 7) & ~7; }
```

x86-64 上，8 字节对齐可以确保：
- `double`（8 字节）、`int64_t` 等类型自然对齐，访问不会跨越缓存行边界
- SIMD 指令（如 SSE2）需要 16/32 字节对齐
- 未对齐访问在某些架构上会触发总线错误

### 5.2 对齐计算

```
n = 1  → align8(1)  = (1+7) & ~7 = 8  & ~7 = 8
n = 8  → align8(8)  = (8+7) & ~7 = 15 & ~7 = 8
n = 9  → align8(9)  = (9+7) & ~7 = 16 & ~7 = 16
n = 17 → align8(17) = (17+7)& ~7 = 24 & ~7 = 24

~7 = ...11111000（低3位为0，实现向下对齐到8的倍数）
```

---

## 6. 内存碎片问题

### 6.1 内部碎片

分配比请求更多的字节（对齐、最小块大小），多出的字节是内部碎片：

```
请求 9 字节 → 对齐后分配 16 字节 → 内部碎片 7 字节
```

### 6.2 外部碎片

总空闲内存足够，但没有一个连续块满足请求：

```
内存状态: [已用8B][空闲8B][已用8B][空闲8B]...
请求 16B: 找不到连续的 16B 空闲块 → 需要合并或 grow()
```

### 6.3 本实现的碎片问题

本 `MmapAllocator` **没有实现空闲块合并**（coalescence），这是一个简化：

```cpp
void deallocate(void* ptr) {
    FreeBlock* blk = (FreeBlock*)((char*)ptr - sizeof(FreeBlock));
    blk->next  = free_list_;    // 直接插回链表头
    free_list_ = blk;           // 不尝试合并相邻空闲块
}
```

生产级分配器（如 dlmalloc）会检查相邻块是否空闲并合并，减少碎片。

---

## 7. 内存映射文件（File-backed mmap）

除了匿名映射，`mmap` 还可以将文件映射到内存：

```c
int fd = open("data.bin", O_RDWR);
void* data = mmap(NULL, file_size,
                  PROT_READ | PROT_WRITE,
                  MAP_SHARED,       // 修改写回文件
                  fd, 0);
close(fd);  // 映射建立后可以关闭 fd

// 直接通过指针访问文件内容
memcpy(data, new_content, size);    // 等效于 write(fd, ...)

munmap(data, file_size);
```

**文件映射的优势：**
- 零拷贝：内核直接用文件的 page cache 作为映射，不需要额外 read() 复制
- 按需加载：只读取实际访问的页（稀疏访问时性能优异）
- 多进程共享：`MAP_SHARED` 映射同一文件的多个进程看到同一物理页

---

## 8. glibc malloc 的设计要点（ptmalloc）

### 8.1 基本结构

```
ptmalloc 设计：

  小块 (< 128 bytes): bin[0..31]  快速 bin，LIFO，无合并
  中块 (< 128 KB):    bin[32..95] 普通 bin，按大小排序
  大块 (>= 128 KB):   每次 mmap，free 时 munmap

  多线程: 每个线程有独立的 arena（减少锁竞争）
          主线程 arena 用 brk，其他线程 arena 用 mmap
```

### 8.2 chunk 头结构（glibc 内部）

```c
struct malloc_chunk {
    size_t mchunk_prev_size;  // 前一块的大小（若前块空闲）
    size_t mchunk_size;       // 本块大小 + 标志位
    // 低3位标志:
    //   bit 0: PREV_INUSE（前一块正在使用）
    //   bit 1: IS_MMAPPED（这块是 mmap 分配的）
    //   bit 2: NON_MAIN_ARENA（非主 arena）
    struct malloc_chunk* fd;  // 空闲时: 前向指针
    struct malloc_chunk* bk;  // 空闲时: 后向指针
};
```

---

## 9. 实验与验证

### 实验 1：观察 mmap 的延迟分配

```cpp
void* mem = mmap(NULL, 100*1024*1024, PROT_READ|PROT_WRITE,
                 MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
// mmap 成功但未分配物理内存

// 强制触发缺页中断
memset(mem, 0, 100*1024*1024);  // 现在才真正分配物理页
```

用 `/proc/self/status` 中的 `VmRSS`（实际物理内存）验证。

### 实验 2：测量分配性能

```cpp
MmapAllocator alloc;
auto t1 = clock();
for (int i = 0; i < 100000; i++) {
    void* p = alloc.allocate(64);
    alloc.deallocate(p);
}
auto t2 = clock();
printf("100k alloc/free: %ld ms\n", (t2-t1)*1000/CLOCKS_PER_SEC);
// 对比: 系统 malloc 通常更快（内部有精心调优的 bin 系统）
```

### 实验 3：观察内存碎片

```cpp
MmapAllocator alloc;
std::vector<void*> ptrs;
// 分配大量小块
for (int i = 0; i < 1000; i++) ptrs.push_back(alloc.allocate(100));
// 释放奇数块（制造碎片）
for (int i = 1; i < 1000; i += 2) alloc.deallocate(ptrs[i]);
alloc.stats();
// 尝试分配一个 200B 的块
// 由于碎片，可能需要 grow() 即使理论上有足够空间
```

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| `mmap` 返回 `MAP_FAILED` 表示失败 | 不是 NULL！必须检查 `== MAP_FAILED` |
| mmap 是惰性分配 | 虚拟地址立即返回，物理页在首次访问时分配 |
| 用户指针 = 块地址 + header 大小 | `free` 时需要减去 header 大小找到块头 |
| 对齐到 8 字节 | 确保 `double`、指针等类型自然对齐 |
| 分割阈值 | 剩余空间 < `sizeof(FreeBlock) + 8` 时不分割 |
| 合并（本实现未做） | 生产级分配器需要合并相邻空闲块减少碎片 |
| 大对象直接 mmap | glibc 对 >= 128KB 的对象直接 mmap，free 时 munmap |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase02_mmap_allocator/test_allocator
```
