# Phase 03 — 链接器：GOT/PLT 与动态链接

## 一、静态链接 vs 动态链接

```mermaid
graph TD
    subgraph 静态链接
        O1[".o 文件"] --> SL["ld 静态链接"]
        STATIC_LIB[".a 静态库\n（.o 的归档）"] --> SL
        SL --> EXE_S["可执行文件\n（包含所有代码）\n自包含，无外部依赖"]
    end

    subgraph 动态链接
        O2[".o 文件"] --> DL["ld 动态链接"]
        SHARED[".so 动态库\n（运行时加载）"] -.-> DL
        DL --> EXE_D["可执行文件\n（只含引用/桩代码）\n运行时需要 .so"]
        EXE_D -->|"运行时"| LD_SO["ld-linux.so\n动态链接器"]
        LD_SO --> SHARED
    end
```

| 特性 | 静态链接 | 动态链接 |
|------|---------|---------|
| 文件大小 | 大（包含所有库代码）| 小（只有桩代码）|
| 运行速度 | 稍快（无运行时解析）| 稍慢（首次调用需解析）|
| 内存占用 | 每个进程独立拷贝 | 物理内存共享 .so |
| 库更新 | 需重新编译链接 | 替换 .so 即可 |
| 可移植性 | 强（无外部依赖）| 弱（依赖系统库版本）|
| 调试 | 容易 | 稍复杂 |

```bash
# 静态链接（-static）
g++ got_plt_demo.cpp -o got_plt_static -static
ldd got_plt_static    # 输出: not a dynamic executable

# 动态链接（默认）
g++ got_plt_demo.cpp -o got_plt_demo
ldd got_plt_demo      # 显示依赖的 .so
```

---

## 二、位置无关代码（PIC）

### 为什么需要 PIC

动态库（`.so`）会被加载到进程地址空间的任意位置（ASLR），因此库中的代码不能包含绝对地址。

**PIC 的核心机制**：将绝对地址引用替换为相对于当前 IP（指令指针）的相对偏移，并通过 GOT 间接寻址。

```bash
# 编译 PIC（动态库必须用 -fPIC）
g++ -fPIC -shared libfoo.cpp -o libfoo.so

# 可执行文件的 PIC（PIE = Position Independent Executable）
g++ -fPIE -pie foo.cpp -o foo
# 现代 GCC 默认启用 PIE
```

### PIC 的代码模式（x86-64）

```asm
; 访问全局变量（通过 GOT）
; 非PIC（不可用于 .so）：
mov rax, [global_var]        ; 绝对地址 → 重定位后地址固定

; PIC（通过 GOT 间接寻址）：
lea rax, [rip + global_var@GOTPCREL]   ; GOT中该变量条目的PC相对偏移
mov rax, [rax]                          ; 从 GOT 读出实际地址
mov eax, [rax]                          ; 读取变量值
```

---

## 三、GOT（Global Offset Table）

### GOT 的结构和用途

GOT 是一个存放**运行时地址**的表，位于 `.got` 节区（数据可写！）：

```
GOT 布局（x86-64）：
  GOT[0] : _DYNAMIC 段的地址（动态链接信息）
  GOT[1] : link_map 结构指针（ld.so 内部）
  GOT[2] : _dl_runtime_resolve 函数地址（PLT 用于首次解析）
  GOT[3] : 第一个函数的运行时地址（如 printf）
  GOT[4] : 第二个函数的运行时地址
  ...
```

**为什么需要 GOT**：
- 代码段（.text）是**只读且共享**的（多进程共用一份物理页）
- 函数地址在运行时才能确定（ASLR）
- 因此将地址单独放在 GOT 中（数据段，每进程独立），代码段通过 GOT 间接访问

```bash
# 查看 GOT
objdump -d -R got_plt_demo | grep -E "GOT|printf"
readelf -r got_plt_demo | head -20   # 查看重定位条目
```

---

## 四、PLT（Procedure Linkage Table）与延迟绑定

### PLT 的结构

PLT（`.plt` 节区）由若干 **16 字节的桩代码（stub）**组成：

```asm
; PLT[0]：公共入口（每次PLT调用都要经过此处？不，只有resolver需要）
printf@plt:
    jmp  [GOT+printf_offset]    ; 跳转到 GOT 中存储的地址
    push  <index>               ; 首次调用时：压入函数编号
    jmp  PLT[0]                  ; 跳转到 resolver

PLT[0]（公共resolver入口）：
    push  [GOT+1]               ; 压入 link_map
    jmp   [GOT+2]               ; 跳转到 _dl_runtime_resolve
```

### 延迟绑定（Lazy Binding）完整流程

```mermaid
sequenceDiagram
    participant App as 应用程序
    participant PLT as printf@plt
    participant GOT as GOT[printf]
    participant Resolver as _dl_runtime_resolve
    participant LibC as libc.so

    Note over App,LibC: 第一次调用 printf
    App->>PLT: call printf@plt
    PLT->>GOT: jmp [GOT[printf]] (GOT初始值=PLT下一行)
    GOT-->>PLT: 返回PLT中的 push+jmp
    PLT->>Resolver: push index; jmp _dl_runtime_resolve
    Resolver->>LibC: 查找 printf 的真实地址
    LibC-->>Resolver: printf 地址 = 0x7f...1234
    Resolver->>GOT: GOT[printf] = 0x7f...1234  (填写！)
    Resolver->>LibC: jmp 0x7f...1234 (执行printf)

    Note over App,LibC: 第二次及以后调用 printf
    App->>PLT: call printf@plt
    PLT->>GOT: jmp [GOT[printf]] (GOT已有真实地址)
    GOT-->>LibC: 直接跳转到 libc.so 的 printf
```

**性能影响**：
- 第一次调用：~100 额外周期（符号查找）
- 后续调用：仅 2 条额外指令（一次 GOT 间接跳转）

### 禁用延迟绑定

```bash
# 启动时立即解析所有符号（BIND_NOW）
LD_BIND_NOW=1 ./got_plt_demo      # 环境变量
g++ -Wl,-z,now got_plt_demo.cpp -o got_plt_now  # 链接时指定
```

---

## 五、代码中的节区分配

代码（got_plt_demo.cpp）展示了 `.data`、`.bss`、`.rodata` 的区别：

```cpp
int global_x = 42;           // → .data (有初始值，占文件空间)
int global_y;                 // → .bss  (无初始值，不占文件空间)
const int const_z = 99;       // → .rodata (只读)
```

验证：
```bash
g++ got_plt_demo.cpp -o got_plt_demo
size got_plt_demo             # text/data/bss 分别的大小
objdump -h got_plt_demo | grep -E "\.data|\.bss|\.rodata"
readelf -s got_plt_demo | grep -E "global_x|global_y|const_z"
```

---

## 六、符号解析规则

### 强符号 vs 弱符号

```cpp
int x = 5;            // 强符号（有初始化值）
int y;                // 弱符号（在同一文件中是强符号，某些情况下是COMMON）

__attribute__((weak))
int z = 10;           // 显式弱符号
```

### 链接时的符号决议规则

```
规则1：强符号只能有一个（多个强符号→链接错误）
规则2：强符号与弱符号同名→使用强符号
规则3：多个弱符号同名→选择占用空间最大的那个
```

```bash
# 查看符号类型
nm got_plt_demo | grep -E "global_x|global_y"
# T = .text（代码）强符号
# D = .data（已初始化数据）强符号
# B = .bss（未初始化数据）
# U = undefined（未定义，需要链接）
# W = weak symbol
```

---

## 七、链接脚本基础

链接器脚本（`.ld` 文件）控制节区的合并和布局：

```ld
/* 最简链接脚本示例 */
SECTIONS {
    . = 0x400000;         /* 起始虚拟地址 */

    .text : {             /* 代码段 */
        *(.text .text.*)  /* 收集所有 .o 的 .text */
    }

    .rodata : {
        *(.rodata .rodata.*)
    }

    . = ALIGN(4096);      /* 页对齐 */

    .data : {
        *(.data)
    }

    .bss : {
        *(.bss)
        *(COMMON)         /* COMMON 符号放入 .bss */
    }
}
```

```bash
# 使用自定义链接脚本
g++ got_plt_demo.cpp -T custom.ld -o custom_linked

# 查看默认链接脚本
ld --verbose | head -100
```

---

## 八、实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase03_linker

# 编译
g++ got_plt_demo.cpp -o got_plt_demo

# 1. 查看 PLT 桩代码
objdump -d -M intel got_plt_demo | grep -A 5 "plt>"

# 2. 查看 GOT 重定位条目
objdump -R got_plt_demo

# 3. 确认 .data/.bss/.rodata 的内容
readelf -s got_plt_demo | grep -E "global_x|global_y|const_z"

# 4. 对比静态和动态链接的文件大小
g++ got_plt_demo.cpp -o got_plt_demo_dynamic
g++ got_plt_demo.cpp -o got_plt_demo_static -static
ls -lh got_plt_demo_dynamic got_plt_demo_static

# 5. 查看动态依赖
ldd got_plt_demo_dynamic

# 6. 运行时观察延迟绑定（strace）
strace -e trace=mmap ./got_plt_demo 2>&1 | head -20
```

---

## 九、常见链接错误解析

| 错误信息 | 原因 | 解决方案 |
|---------|------|---------|
| `undefined reference to 'foo'` | foo 未定义/未链接 | 添加库 `-lfoo` 或源文件 |
| `multiple definition of 'bar'` | 两个 .o 都定义了 bar | 检查头文件中的 inline/static |
| `cannot find -lxxx` | 找不到 libxxx.so | 安装库或添加 `-L/path` |
| `relocation truncated to fit` | 地址范围超出重定位类型 | 检查代码段大小，考虑 `-mcmodel=large` |
| `version GLIBC_2.XX not found` | 编译版本高于运行版本 | 在目标版本上编译，或静态链接 |
