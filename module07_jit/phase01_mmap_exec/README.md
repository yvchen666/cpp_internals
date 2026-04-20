# Phase 01 — mmap 可执行内存与 JIT 入门

## 一、为什么需要 mmap 可执行内存？

现代操作系统强制执行 **NX（No-Execute）/ DEP（Data Execution Prevention）**：
- 普通堆内存（`malloc`/`new`）：可读可写，**不可执行**
- 代码段（`.text`）：可读可执行，**不可写**
- 这防止了缓冲区溢出攻击中的 shellcode 注入

JIT 编译器需要在运行时**生成并执行**机器码，必须绕过 NX：

```mermaid
flowchart TD
    A["mmap(NULL, size,\nPROT_READ|PROT_WRITE,\nMAP_PRIVATE|MAP_ANON)"]
    B["向内存写入机器码字节"]
    C["mprotect(ptr, size,\nPROT_READ|PROT_EXEC)"]
    D["转换为函数指针并调用"]

    A --> B --> C --> D

    style B fill:#ffeb3b
    style C fill:#4caf50,color:#fff
    style D fill:#2196f3,color:#fff
```

**W^X 原则**：同一页内存不能同时可写和可执行（安全策略）。
做法：先 WRITE，写完后 `mprotect` 改为 EXEC，执行完如需修改再 mprotect 回 WRITE。

---

## 二、mmap 参数详解

```cpp
void* mmap(
    void*  addr,   // NULL = 让内核选择地址
    size_t length, // 分配大小（页对齐，通常4KB倍数）
    int    prot,   // 保护标志（见下）
    int    flags,  // 映射类型（见下）
    int    fd,     // -1 (匿名映射)
    off_t  offset  // 0  (匿名映射)
);

// prot 标志（可组合）:
PROT_READ    = 0x1   // 可读
PROT_WRITE   = 0x2   // 可写
PROT_EXEC    = 0x4   // 可执行
PROT_NONE    = 0x0   // 无权限

// flags（必选其一）:
MAP_SHARED   // 共享映射（修改可见给其他进程）
MAP_PRIVATE  // 私有映射（COW，修改不影响其他进程）
MAP_ANONYMOUS // 匿名映射（不关联文件）
```

---

## 三、最简单的 JIT：返回 42

```cpp
// 要生成的函数体（Intel x86-64）：
// mov eax, 42   → 机器码: B8 2A 00 00 00
// ret           → 机器码: C3

uint8_t code[] = { 0xB8, 0x2A, 0x00, 0x00, 0x00,  // mov eax, 42
                   0xC3 };                           // ret

// 1. 分配可写内存
void* mem = mmap(NULL, sizeof(code),
                 PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

// 2. 写入机器码
memcpy(mem, code, sizeof(code));

// 3. 改为可执行
mprotect(mem, sizeof(code), PROT_READ | PROT_EXEC);

// 4. 调用！
typedef int (*func_t)();
func_t f = (func_t)mem;
int result = f();  // result == 42 ✓

// 5. 释放
munmap(mem, sizeof(code));
```

---

## 四、x86-64 常用机器码速查

| 汇编 | 机器码（十六进制）| 说明 |
|------|-----------------|------|
| `mov eax, 42` | `B8 2A 00 00 00` | 32位立即数→eax |
| `mov rax, 42` | `48 B8 2A 00 00 00 00 00 00 00` | 64位立即数→rax |
| `ret` | `C3` | 返回 |
| `nop` | `90` | 空操作 |
| `add eax, edi` | `01 F8` | eax += edi |
| `imul eax, edi` | `0F AF C7` | eax *= edi |
| `push rbp` | `55` | 保存帧指针 |
| `pop rbp` | `5D` | 恢复帧指针 |
| `mov rbp, rsp` | `48 89 E5` | 建立栈帧 |

---

## 五、运行实验

```bash
./phase01_mmap_exec/phase01_jit_test

# 预期输出：
# JIT function returned: 42  ✓
# JIT add(3, 4) returned: 7  ✓
# Memory: mmap'd 4096 bytes at 0x7f...
# After mprotect: PROT_READ|PROT_EXEC
```
