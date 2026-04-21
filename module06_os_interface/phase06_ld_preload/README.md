# Phase 06 — LD_PRELOAD 与 malloc 拦截

## 概述

本 Phase 展示 Linux 动态链接器的符号查找机制，通过 `LD_PRELOAD` 环境变量将自定义共享库注入到任意进程，从而拦截 `malloc`/`free`/`calloc` 调用，统计内存分配次数、总字节数和潜在泄漏。这是轻量级内存分析工具（如 valgrind、AddressSanitizer 的简化原型）的底层原理。

---

## 1. 动态链接器的符号查找顺序

### 1.1 默认查找顺序

当程序调用 `malloc()` 时，动态链接器按以下顺序查找符号定义：

```
符号查找顺序（从高到低优先级）：

1. 主程序本身（若有同名函数）
2. LD_PRELOAD 指定的库（最高拦截优先级！）
3. DT_NEEDED 依赖库（按链接顺序）
4. libc.so（标准 C 库）
5. 其他系统库
```

**LD_PRELOAD 的本质**：把你的库插入到查找链的最前面，"抢先"定义 `malloc` 等符号，让所有对这些符号的引用都指向你的实现。

### 1.2 查找顺序可视化

```
程序调用 malloc(100)
     │
     ▼
动态链接器查找 "malloc"：
  ┌─────────────────────────────────────────────────────┐
  │ 1. 检查 LD_PRELOAD=./malloc_hook.so               │
  │    → 找到！返回 malloc_hook.so 中的 malloc         │
  └─────────────────────────────────────────────────────┘
        ↓ 找到即停止，不继续查找
  ┌─────────────────────────────────────────────────────┐
  │ 2. 不会到达这里：libc.so 中的原始 malloc            │
  └─────────────────────────────────────────────────────┘
```

---

## 2. dlsym(RTLD_NEXT, ...) 的作用

拦截函数后，通常还需要调用"下一个"同名函数（即真正的 `malloc`）：

```cpp
// 获取动态链接器中排在当前库之后的下一个 "malloc" 符号
real_malloc = (void*(*)(size_t))dlsym(RTLD_NEXT, "malloc");
```

**RTLD_NEXT 的语义**：从当前库在链接顺序中的**下一个库**开始搜索指定符号。

```
符号链（使用 LD_PRELOAD 后）：
  malloc_hook.so → libc.so → ...

dlsym(RTLD_NEXT, "malloc") 从 malloc_hook.so 的下一个开始搜索：
  → 在 libc.so 中找到原始 malloc
  → 返回 libc 版本的 malloc 函数指针
```

---

## 3. 代码详解

### 3.1 初始化：避免鸡生蛋问题

```cpp
static void* (*real_malloc)(size_t) = nullptr;

static void init() {
    if (initialized) return;
    initialized = 1;
    // 问题：dlsym() 内部可能调用 malloc()！
    // 若 malloc 尚未初始化就调用 dlsym，会无限递归
    real_malloc = (void*(*)(size_t))dlsym(RTLD_NEXT, "malloc");
    // 解决方案：calloc 在初始化期间使用 fallback 实现（见 calloc 部分）
}

// __attribute__((constructor)) 确保库加载时就执行 init
__attribute__((constructor))
static void on_load() { init(); }
```

### 3.2 malloc 拦截

```cpp
extern "C" void* malloc(size_t size) {
    init();
    void* ptr = real_malloc(size);      // 调用真正的 malloc
    if (ptr) {
        // __sync_fetch_and_add: GCC 内置的原子加法（线程安全）
        __sync_fetch_and_add(&total_allocs, 1);
        __sync_fetch_and_add(&total_bytes, (long long)size);
    }
    return ptr;
}
```

**`extern "C"` 的必要性：**
- 没有 `extern "C"`，C++ 编译器会对函数名进行 mangling（如 `_Z6mallocm`）
- 动态链接器按字面名称 `"malloc"` 查找符号，mangling 后的名称无法匹配

### 3.3 calloc 的特殊处理

```cpp
extern "C" void* calloc(size_t nmemb, size_t size) {
    init();
    if (!real_calloc) {
        // ⚠️ 特殊情况：dlsym() 可能在内部调用 calloc
        // 此时 real_calloc 还未初始化，形成循环
        // 解决：用 real_malloc + memset 代替
        void* p = real_malloc ? real_malloc(nmemb * size) : nullptr;
        if (p) memset(p, 0, nmemb * size);
        return p;
    }
    void* ptr = real_calloc(nmemb, size);
    // ...统计...
    return ptr;
}
```

### 3.4 统计与析构

```cpp
__attribute__((destructor))
static void on_unload() {
    fprintf(stderr, "\n=== malloc_hook statistics ===\n");
    fprintf(stderr, "  malloc calls:  %lld\n", total_allocs);
    fprintf(stderr, "  free   calls:  %lld\n", total_frees);
    fprintf(stderr, "  total bytes:   %lld\n", total_bytes);
    fprintf(stderr, "  leaked allocs: %lld\n", total_allocs - total_frees);
    // total_allocs - total_frees > 0 说明有内存泄漏
}
```

---

## 4. `__attribute__((constructor/destructor))`

### 4.1 原理

GCC 属性，将函数放入 `.init_array`（constructor）或 `.fini_array`（destructor）段：

```
程序启动过程：
  _start → __libc_start_main
         → 运行 .init_array 中的所有函数（按优先级，constructor 在这里执行）
         → main()
         → 运行 .fini_array 中的所有函数（destructor 在这里执行）
         → exit()
```

### 4.2 优先级

```cpp
// 高优先级（数字越大越先执行）
__attribute__((constructor(200)))
void init_first() { /* 先于优先级 100 执行 */ }

__attribute__((constructor(100)))
void init_second() { /* 后于优先级 200 执行 */ }

// 无优先级（在有优先级的之后执行）
__attribute__((constructor))
void init_last() {}
```

---

## 5. 完整使用流程

### 5.1 编译为共享库

```bash
g++ -shared -fPIC -O2 malloc_hook.cpp -o malloc_hook.so -ldl
# -shared: 生成共享库（.so）
# -fPIC: 位置无关代码（共享库必须）
# -ldl: 链接 libdl，提供 dlsym 函数
```

### 5.2 注入到目标程序

```bash
# 方式 1: 环境变量
LD_PRELOAD=./malloc_hook.so ./my_program

# 方式 2: 对所有程序生效（危险！只在测试环境使用）
export LD_PRELOAD=/path/to/malloc_hook.so
./any_program

# 方式 3: 只针对特定命令
LD_PRELOAD=./malloc_hook.so python3 my_script.py
```

### 5.3 典型输出

```
$ LD_PRELOAD=./malloc_hook.so ls /tmp

file1.txt  file2.txt

=== malloc_hook statistics ===
  malloc calls:  47
  free   calls:  42
  total bytes:   15234
  leaked allocs: 5
==============================
```

---

## 6. 内存泄漏检测原理

### 6.1 基础版本（本实现）

只统计分配次数，不追踪每次分配的地址：
- 优点：极低开销（只有两个原子加法）
- 缺点：只能知道是否有泄漏，不知道泄漏在哪里

### 6.2 进阶版本：记录分配地址

```cpp
// 改进：记录每次分配的地址和调用栈
#include <map>
static std::map<void*, size_t> live_allocs;  // 地址 → 大小

extern "C" void* malloc(size_t size) {
    void* ptr = real_malloc(size);
    if (ptr) {
        live_allocs[ptr] = size;  // 记录
    }
    return ptr;
}

extern "C" void free(void* ptr) {
    live_allocs.erase(ptr);  // 移除
    real_free(ptr);
}

// 退出时，live_allocs 中剩余的条目就是泄漏的内存
```

### 6.3 与工业级工具的对比

| 工具 | 实现原理 | 开销 | 功能 |
|------|---------|------|------|
| 本实现 | LD_PRELOAD + 计数 | 极低 | 泄漏计数 |
| Valgrind Memcheck | 二进制插桩 | 5-20x 慢 | 完整泄漏/越界检测 |
| AddressSanitizer | 编译时插桩 | 2x 慢 | 越界/UAF/泄漏 |
| TCMalloc Heap Profiler | LD_PRELOAD + 采样 | 低 | 堆内存分配热点 |
| jemalloc stats | 替换 malloc 实现 | 极低 | 分配统计 |

---

## 7. 安全考量

### 7.1 setuid 程序忽略 LD_PRELOAD

Linux 动态链接器对提权程序（setuid/setgid）**忽略** `LD_PRELOAD`：

```bash
# 普通程序：LD_PRELOAD 生效
LD_PRELOAD=./hook.so ./normal_program   # 正常注入

# setuid 程序：LD_PRELOAD 被忽略（安全防护）
LD_PRELOAD=./hook.so /usr/bin/passwd    # hook.so 不会被加载！
```

原因：若允许向 setuid 程序注入代码，攻击者可以通过注入 `malloc` hook 来在 root 进程中执行任意代码，实现权限提升。

### 7.2 其他安全限制

- 安全沙箱（seccomp、容器）可能限制加载额外的共享库
- 使用 `-z nodlopen` 链接选项可以阻止运行时 dlopen
- 静态链接的程序不受 LD_PRELOAD 影响

---

## 8. 符号插入的其他应用

### 8.1 测试替身（Test Double）

```bash
# 将真实的网络函数替换为模拟版本，用于单元测试
LD_PRELOAD=./mock_network.so ./unit_tests
```

### 8.2 性能追踪

```cpp
// 拦截 open/read/write，统计 I/O 延迟
extern "C" ssize_t read(int fd, void* buf, size_t count) {
    auto t1 = now();
    ssize_t ret = real_read(fd, buf, count);
    io_latency += now() - t1;
    return ret;
}
```

### 8.3 错误注入（Fault Injection）

```cpp
// 按概率让 malloc 返回 NULL，测试程序的 OOM 处理
extern "C" void* malloc(size_t size) {
    if (rand() % 100 < failure_rate) return nullptr;  // 模拟内存不足
    return real_malloc(size);
}
```

---

## 9. 动态链接器的工作原理

### 9.1 ELF 符号表

共享库的符号通过 ELF `.dynsym` 节（动态符号表）导出：

```bash
# 查看 malloc_hook.so 导出的符号
nm -D malloc_hook.so | grep " T "
# 输出: 0000... T malloc
#        0000... T free
#        0000... T calloc

# 查看目标程序需要的符号（未定义符号）
nm -D ./my_program | grep " U "
# 输出: U malloc
#        U free
```

### 9.2 PLT/GOT 机制

```
程序调用 malloc 的实际路径（首次调用）：

  call malloc@PLT        ← 调用 PLT（Procedure Linkage Table）桩代码
     │
     ▼
  PLT[malloc]:
    jmp *GOT[malloc]     ← 跳转到 GOT（Global Offset Table）中的地址
     │
     ▼
  （首次）GOT[malloc] 指向链接器的解析代码 _dl_runtime_resolve
     │
     ▼
  _dl_runtime_resolve:
    按符号查找顺序找到 malloc 的实现
    更新 GOT[malloc] 为实际地址
    跳转到实际函数

  （后续调用）GOT[malloc] 直接指向实际函数，无需再解析
```

`LD_PRELOAD` 的库优先于 libc 被加载，因此 GOT 最终填入的是 hook 版本的地址。

---

## 10. 实验：验证拦截效果

### 实验 1：简单计数测试

```bash
# 编写一个简单的测试程序
cat > test_alloc.c << 'EOF'
#include <stdlib.h>
int main() {
    void* p1 = malloc(100);
    void* p2 = malloc(200);
    free(p1);
    // 故意不 free(p2)，模拟泄漏
    return 0;
}
EOF
gcc test_alloc.c -o test_alloc
LD_PRELOAD=./malloc_hook.so ./test_alloc
# 预期输出: leaked allocs: 1 (p2 未释放)
```

### 实验 2：对真实程序注入

```bash
# 对 Python 解释器注入
LD_PRELOAD=./malloc_hook.so python3 -c "print('hello')"
# 观察 Python 解释器的内存分配模式

# 对 ls 命令注入
LD_PRELOAD=./malloc_hook.so ls /usr/lib
# 统计 ls 的 malloc 调用次数
```

### 实验 3：用 ldd 验证库加载

```bash
# 查看 LD_PRELOAD 是否生效
LD_PRELOAD=./malloc_hook.so ldd ./test_alloc
# malloc_hook.so 应出现在依赖列表的最前面
```

---

## 11. 关键规则汇总

| 规则 | 说明 |
|------|------|
| `extern "C"` 必须 | C++ name mangling 会导致符号名不匹配 |
| `-shared -fPIC` 必须 | 共享库必须是位置无关代码 |
| `-ldl` 必须链接 | `dlsym` 在 libdl 中 |
| `RTLD_NEXT` 获取下一个符号 | 不是 `RTLD_DEFAULT`（会找到自己） |
| calloc 初始化期间可能循环调用 | 需要 fallback 实现 |
| `__attribute__((constructor))` 用于初始化 | 比手动调用 init 更可靠 |
| setuid 程序忽略 LD_PRELOAD | 安全防护，不可绕过 |
| 原子操作保证线程安全 | `__sync_fetch_and_add` |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)

# 或手动编译
g++ -shared -fPIC -O2 \
    module06_os_interface/phase06_ld_preload/malloc_hook.cpp \
    -o malloc_hook.so -ldl

# 使用
LD_PRELOAD=./malloc_hook.so ls /tmp
LD_PRELOAD=./malloc_hook.so ./build/phase06_ld_preload/test_app
```
