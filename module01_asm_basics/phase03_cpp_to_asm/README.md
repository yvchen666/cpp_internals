# Phase 03 — C++ 源码 → 汇编映射

> **核心问题**：你写的每一行 C++ 代码，编译器究竟生成了什么？
> 理解这种映射关系，才能真正做到"写出编译器友好的代码"，并在需要时准确预测性能。

---

## 一、为什么要看汇编？

作为 C++ 程序员，阅读汇编有以下几个核心价值：

1. **调试**：当行为不符合预期时，汇编是最终仲裁者
2. **性能优化**：看到编译器是否生成了你期望的指令（向量化、展开、内联等）
3. **理解 C++ 语义**：虚函数、异常、RAII 的代价一目了然
4. **安全分析**：缓冲区溢出、整数溢出的边界条件在汇编层更清晰

本阶段通过 5 个典型 C++ 构造，系统地建立 C++ ↔ 汇编的映射模型。

---

## 二、if/else → cmp + 条件跳转

### 2.1 基本模式

C++ 的条件分支在汇编中通过 **cmp（比较）+ jcc（条件跳转）** 实现：

```
C++:          if (x > 0) { A } else { B }

汇编流程:
  cmp x, 0      ; 执行 x - 0，设置 FLAGS 寄存器
  jle  .else    ; 如果 ≤ 0，跳转到 else 分支
  ; ... A 的代码 ...
  jmp  .end
.else:
  ; ... B 的代码 ...
.end:
```

### 2.2 常用条件跳转指令

| C++ 运算符 | 有符号跳转 | 无符号跳转 | 标志条件 |
|-----------|-----------|-----------|---------|
| `==` | `je` / `jz` | `je` / `jz` | ZF=1 |
| `!=` | `jne` / `jnz` | `jne` / `jnz` | ZF=0 |
| `>` | `jg` | `ja` | ZF=0 且 SF=OF（有符号）|
| `>=` | `jge` | `jae` | SF=OF（有符号）|
| `<` | `jl` | `jb` | SF≠OF（有符号）|
| `<=` | `jle` | `jbe` | ZF=1 或 SF≠OF |

### 2.3 `classify(int x)` 完整标注

```cpp
// C++ 代码
int classify(int x) {
    if (x > 0) return 1;
    if (x < 0) return -1;
    return 0;
}
```

对应 x86-64 汇编（-O0）：

```asm
; 参数 x 在 EDI
classify:
    ; if (x > 0)
    cmp   edi, 0        ; 计算 x - 0，更新 FLAGS（不保存结果）
    jle   .check_neg    ; 如果 x <= 0，跳到下一个 if
    mov   eax, 1        ; return 1
    ret

.check_neg:
    ; if (x < 0)
    cmp   edi, 0
    jge   .zero         ; 如果 x >= 0，跳到 return 0
    mov   eax, -1       ; return -1
    ret

.zero:
    xor   eax, eax      ; return 0（xor 比 mov eax,0 更短、更快）
    ret
```

对应 x86-64 汇编（-O2，编译器优化后）：

```asm
classify:
    ; 编译器可能生成更紧凑的形式，利用 test 和 setXX 指令
    test  edi, edi      ; 测试 x & x（等价于 cmp edi, 0 但更短）
    jle   .not_positive
    mov   eax, 1
    ret
.not_positive:
    sar   edi, 31       ; 算术右移31位：若x<0则edi=-1，否则=0
    mov   eax, edi      ; 复用这个结果
    ret
    ; 聪明！利用算术右移符号扩展的性质，避免第二次比较
```

### 2.4 `test` vs `cmp`

```asm
; cmp a, b  等价于  a - b （丢弃结果，只保留FLAGS）
cmp eax, 0    ; 设置 FLAGS based on (eax - 0)

; test a, b  等价于  a AND b（丢弃结果，只保留FLAGS）
test eax, eax ; 设置 FLAGS based on (eax AND eax = eax)
              ; 当 eax=0 时 ZF=1，当 eax<0（符号位1）时 SF=1
              ; 用于判断零/非零/正/负，比 cmp eax,0 节省1字节
```

---

## 三、for/while 循环 → 初始化 + 条件检查 + 循环体

### 3.1 循环的汇编结构

C++ `for` 循环有两种主要汇编模式：

**前测试（test-at-top）**：先检查条件，用于 `for`/`while`（可能零次执行）：
```asm
    ; 初始化
    xor   ecx, ecx     ; i = 0
    jmp   .check        ; 先跳到条件检查

.loop_body:
    ; ... 循环体 ...
    inc   ecx           ; i++

.check:
    cmp   ecx, esi      ; i < n?
    jl    .loop_body    ; 是则继续
    ; 循环结束
```

**后测试（test-at-bottom）**：先执行再检查，用于 `do-while`（至少一次）：
```asm
.loop_body:
    ; ... 循环体 ...
    inc   ecx
    cmp   ecx, esi
    jl    .loop_body    ; 条件成立则继续
```

编译器经常将 `for`/`while` 优化为**后测试形式**（减少一次跳转），方法是在循环前加入一次边界检查：

```asm
    ; 优化后的 for (i=0; i<n; i++) 模式（-O2 典型输出）
    test  esi, esi       ; if (n == 0)
    jle   .done          ; 直接跳出（避免进入循环后立刻退出）

    xor   ecx, ecx       ; i = 0
.loop_body:
    ; ... 循环体 ...
    inc   ecx
    cmp   ecx, esi
    jl    .loop_body

.done:
```

### 3.2 `sum_array` 完整标注

```cpp
// C++ 代码
int sum_array(const int* arr, int n) {
    int sum = 0;
    for (int i = 0; i < n; i++)
        sum += arr[i];
    return sum;
}
```

```asm
; 参数: rdi = arr（指针），esi = n（整数）
sum_array:
    ; -O0 版本（最直白）:
    xor   eax, eax        ; sum = 0
    xor   ecx, ecx        ; i = 0
    jmp   .check

.loop:
    mov   edx, [rdi + rcx*4]  ; edx = arr[i]（偏移 = i * 4字节）
    add   eax, edx             ; sum += arr[i]
    inc   ecx                  ; i++

.check:
    cmp   ecx, esi             ; i < n?
    jl    .loop

    ret                        ; 返回 eax = sum

; -O2 版本（带循环展开/自动向量化，更复杂但更快）
; 编译器可能生成 SSE/AVX 版本：用 PADDD 对4个int同时求和
```

### 3.3 循环优化模式对比

| 优化技术 | 原理 | 对汇编的影响 |
|---------|------|-------------|
| 循环展开（Unrolling） | 减少循环控制指令数量 | 循环体内重复多次，`inc i` 变成 `add i, 4` |
| 自动向量化（Auto-vectorization） | 用 SIMD 指令并行处理多个元素 | 出现 `movdqu`/`paddd`/`vpcmpeqd` 等 |
| 循环不变量外提（LICM） | 把循环内不变的计算移出 | 循环外多一条指令，循环内少一条 |
| 后测试转换 | 减少跳转次数 | `jl` 在底部，顶部多一个初始检查 |

---

## 四、switch → 跳转表 vs if-chain

### 4.1 两种实现策略

编译器根据 `case` 值的**密集程度**和**数量**选择策略：

```mermaid
graph TD
    A[switch 语句] --> B{case 数量 >= 阈值?}
    B -->|是| C{case 值密集?}
    B -->|否| D[if-chain 实现]
    C -->|是| E[跳转表 jump table]
    C -->|否| F[混合：二分搜索 + 跳转表]
```

### 4.2 跳转表原理

当 `case` 值连续（如 0,1,2,...,6）时，编译器构建一个**指针数组**：

```
跳转表（存储在 .rodata 段）:
  table[0] = &&case_0   ; 指向 case 0 的代码地址
  table[1] = &&case_1
  table[2] = &&case_2
  ...
  table[6] = &&case_6

汇编指令: jmp [table + rdi*8]  ; 一条指令直接跳转！
```

**时间复杂度**：O(1)（与 case 数量无关）

### 4.3 `day_name` 完整标注

```cpp
// C++ 代码（7个连续 case，会生成跳转表）
const char* day_name(int d) {
    switch (d) {
        case 0: return "Sunday";
        case 1: return "Monday";
        // ...
        case 6: return "Saturday";
        default: return "Unknown";
    }
}
```

```asm
day_name:
    ; 参数 d 在 EDI
    ; 步骤1：范围检查（处理 default）
    cmp   edi, 6          ; d > 6?
    ja    .default        ; 无符号比较：d > 6 或 d < 0（负数变成大无符号数）

    ; 步骤2：使用跳转表
    lea   rax, [rip + .jump_table]   ; RIP 相对寻址：加载跳转表地址
    mov   rax, [rax + rdi*8]         ; 读取 table[d]（每个条目 8 字节 = 指针大小）
    jmp   rax                         ; 跳转到对应 case

.jump_table:
    .quad .case_0         ; table[0] = "Sunday" 的返回代码地址
    .quad .case_1         ; table[1] = "Monday" ...
    .quad .case_2
    .quad .case_3
    .quad .case_4
    .quad .case_5
    .quad .case_6

.case_0:
    lea   rax, [rip + .str_sunday]
    ret
; ... 其余 case ...

.default:
    lea   rax, [rip + .str_unknown]
    ret
```

### 4.4 if-chain 实现（case 稀疏时）

```cpp
switch (x) {
    case 1:   return "one";
    case 100: return "hundred";
    case 999: return "lots";
}
```

由于 case 值稀疏（间距大），生成跳转表会浪费大量内存，编译器改用 if-chain：

```asm
    cmp  edi, 1
    je   .case_1
    cmp  edi, 100
    je   .case_100
    cmp  edi, 999
    je   .case_999
    ; default...
```

---

## 五、struct 内存布局与字段访问

### 5.1 对齐规则

C++ 结构体中每个字段必须放在**自然对齐**的地址（地址是字段大小的整数倍）：

```cpp
struct Point3D {
    float x;   // 4字节，offset 0（对齐到 4）
    float y;   // 4字节，offset 4（对齐到 4）
    float z;   // 4字节，offset 8（对齐到 4）
    int   id;  // 4字节，offset 12（对齐到 4）
};             // sizeof = 16（无填充，已自然对齐）
```

对比一个有填充的例子：

```cpp
struct Padded {
    char  a;   // offset 0（1字节）
               // padding: 3字节（使下一个字段 4 字节对齐）
    int   b;   // offset 4（4字节）
    char  c;   // offset 8（1字节）
               // padding: 7字节（使整体 8 字节对齐）
    long  d;   // offset 16（8字节）
};             // sizeof = 24
```

结构体整体的 `sizeof` 必须是**最大字段对齐要求**的整数倍（用于数组元素连续放置）。

### 5.2 字段访问 = 基址 + 偏移量

```cpp
float point_length_squared(const Point3D& p) {
    return p.x*p.x + p.y*p.y + p.z*p.z;
}
```

```asm
; 参数: rdi = &p（Point3D 的引用 = 指针）
point_length_squared:
    movss xmm0, [rdi+0]   ; xmm0 = p.x（offset 0，4字节浮点）
    movss xmm1, [rdi+4]   ; xmm1 = p.y（offset 4）
    movss xmm2, [rdi+8]   ; xmm2 = p.z（offset 8）
    ; 注意: [rdi+12] 是 p.id，不需要访问

    mulss xmm0, xmm0      ; xmm0 = x*x（mulss = scalar single-precision multiply）
    mulss xmm1, xmm1      ; xmm1 = y*y
    mulss xmm2, xmm2      ; xmm2 = z*z

    addss xmm0, xmm1      ; xmm0 = x*x + y*y
    addss xmm0, xmm2      ; xmm0 = x*x + y*y + z*z

    ret                   ; 返回值在 XMM0（浮点返回约定）
```

### 5.3 数组中的结构体访问

```asm
; Point3D arr[N]；访问 arr[i].y
; sizeof(Point3D) = 16，y 的 offset = 4
; 地址 = base + i * 16 + 4
lea  rax, [rdi + rsi*16]   ; rax = &arr[i]（如果 rdi=arr, rsi=i）
movss xmm0, [rax + 4]      ; xmm0 = arr[i].y
```

---

## 六、虚函数调用 → vtable 间接跳转

### 6.1 对象的内存表示

每个含虚函数的类实例，首 8 字节是一个指向 **vtable** 的指针：

```
内存布局（Animal 对象，sizeof = 16）:
  ┌──────────────────────────────────┐
  │  [obj+0]  vtable 指针（8字节）   │ → 指向该类的虚函数表
  │  [obj+8]  int id（4字节）        │
  │  [obj+12] padding（4字节）       │
  └──────────────────────────────────┘

vtable 本身（存储在 .rodata 段）:
  ┌──────────────────────────────────┐
  │  [vtable+0]  Animal::sound 地址  │ ← 或 Dog::sound / Cat::sound
  │  [vtable+8]  Animal::~Animal 地址│
  │  [vtable+16] ...其他虚函数...    │
  └──────────────────────────────────┘
```

```mermaid
graph LR
    DOG[Dog 对象\n[obj+0] = vptr] --> DVTABLE[Dog 的 vtable\n[0] = Dog::sound\n[8] = Dog::~Dog]
    CAT[Cat 对象\n[obj+0] = vptr] --> CVTABLE[Cat 的 vtable\n[0] = Cat::sound\n[8] = Cat::~Cat]
    DVTABLE --> DSOUND[Dog::sound:\n return 1]
    CVTABLE --> CSOUND[Cat::sound:\n return 2]
```

### 6.2 虚函数调用的汇编

```cpp
int make_sound(const Animal& a) {
    return a.sound();  // 虚函数调用：运行时才知道调哪个
}
```

```asm
; 参数: rdi = &a（Animal 的引用，即指向对象的指针）
make_sound:
    ; 步骤1：从对象首地址读取 vtable 指针
    mov  rax, [rdi]        ; rax = *(Animal**)(&a) = vtable 指针

    ; 步骤2：从 vtable 读取 sound() 的地址（sound 是第0个虚函数）
    ; 步骤3：调用
    call [rax]             ; 调用 vtable[0]，即 sound()
    ; 等价于：call [rax + 0]（sound 在 vtable 偏移 0 处）

    ; 注意：this 指针（rdi）保持不变，被透传给 sound()
    ret
```

与直接调用的对比：

```asm
; 非虚函数调用（直接调用，编译时确定地址）:
call _ZN6Animal5soundEv   ; 直接调用，只有1次间接

; 虚函数调用（间接调用，运行时确定地址）:
mov  rax, [rdi]           ; 加载 vtable 指针（1次内存读取）
call [rax + offset]       ; 调用虚函数（1次内存读取 + 跳转）
; 共 2 次额外内存访问！（如果 vtable 不在 cache 中，代价高）
```

### 6.3 虚析构函数的开销

```cpp
struct Animal {
    virtual ~Animal() = default;  // 虚析构函数
};
```

虚析构函数会在 vtable 中占据一个或两个槽（完整的析构和删除析构），删除一个 `Animal*` 指针时需要通过 vtable 找到正确的析构函数。

---

## 七、内联函数的汇编效果

### 7.1 内联消除 call 指令

```cpp
inline int square(int x) { return x * x; }

__attribute__((noinline))
int use_square(int x) {
    return square(x);  // inline 展开
}
```

```asm
; 没有内联时（如果 square 是 noinline）:
use_square:
    call _Z6squarei    ; 1次函数调用开销（保存/恢复寄存器等）
    ret

; 内联后（正常情况）:
use_square:
    imul edi, edi      ; 直接展开：x * x
    mov  eax, edi
    ret
; 完全没有 call 指令！
```

### 7.2 内联的代价与收益

| 方面 | 有内联 | 无内联 |
|------|--------|--------|
| 函数调用开销 | 无（call/ret 消除） | 有（约 3-5 cycle） |
| 参数传递 | 无（寄存器重用） | 有（需设置 RDI/RSI 等）|
| 代码体积 | 增大（每次调用处展开一份）| 减小（只有一份函数体）|
| 指令 cache 效率 | 可能更差（代码膨胀）| 可能更好 |
| 跨调用点优化 | 可以（看到完整上下文）| 不可以（编译器只看调用点）|

**编译器实际决策**：短函数（≤5条指令）通常内联；递归函数不内联；`__attribute__((always_inline))` 强制内联。

---

## 八、完整的 C++ → 汇编映射速查表

```
┌────────────────────────────────────────────────────────────┐
│  C++ 构造            汇编实现                               │
├────────────────────────────────────────────────────────────┤
│  if (a > b)         cmp a, b + jle .else                  │
│  if (x == 0)        test x, x + jnz .else                 │
│  for (i=0; i<n; i++)  初始化 + 条件 + inc + jl (后测试)    │
│  do { } while (cond)  循环体 + cond + jXX .top            │
│  switch(d) {0..6}   cmp d,6 + ja .default + jmp table[d]  │
│  switch(稀疏)        cmp + je 链（if-chain）               │
│  struct.field       [base + offset]（编译时常量偏移）       │
│  arr[i]             [base + i * sizeof(elem)]              │
│  virtual f()        mov rax,[rdi] + call [rax+offset]      │
│  inline f()         直接展开，无 call 指令                  │
│  int x = 0          xor eax,eax（比 mov eax,0 更短）       │
│  bool to int        movzx（零扩展，bool 是 1字节）          │
└────────────────────────────────────────────────────────────┘
```

---

## 九、常见陷阱

### 陷阱 1：`ja` vs `jg` 的区别（无符号 vs 有符号比较）

```cpp
// switch (d) 中的范围检查：d < 0 || d > 6
// 编译器用无符号比较 ja（above）来同时处理负数！
// 因为负数在无符号解释下是大数（如 -1 = 0xFFFFFFFF > 6）
cmp  edi, 6
ja   .default  // 一条指令同时处理 d<0 和 d>6 的情况！
```

### 陷阱 2：结构体大小陷阱

```cpp
struct Bad {
    char  a;  // 1字节
    long  b;  // 8字节，但需要8字节对齐
              // → 7字节填充
              // sizeof(Bad) = 16，而不是 9！
};

// 优化：大字段放前面
struct Good {
    long  b;  // offset 0（8字节对齐）
    char  a;  // offset 8
              // 7字节尾部填充
              // sizeof(Good) = 16，相同，但字段访问更自然
};

// 最优：按对齐从大到小排列
struct Best {
    long   b;  // 8
    int    c;  // 4
    short  d;  // 2
    char   a;  // 1
    char   e;  // 1
               // sizeof = 16（无额外填充）
};
```

### 陷阱 3：虚函数表指针使 sizeof 变大

```cpp
struct WithoutVirtual { int x, y; };       // sizeof = 8
struct WithVirtual { virtual void f(); int x, y; };  // sizeof = 16
// 多了 8 字节的 vtable 指针！
```

### 陷阱 4：负数的算术右移行为

```asm
; C++: int sign = (x >> 31)  不是 C++ 标准行为（实现定义）！
; 但 GCC 生成:
sar  edi, 31   ; 算术右移（符号扩展）: x<0 时得 -1，x≥0 时得 0
```

---

## 十、实验：观察编译器输出

### 实验 1：Godbolt 在线分析

访问 https://godbolt.org，粘贴以下代码，编译器选 `x86-64 gcc`：

```cpp
// 测试1: if/else 优化
int classify(int x) {
    if (x > 0) return 1;
    if (x < 0) return -1;
    return 0;
}

// 测试2: 循环向量化
int sum(int* arr, int n) {
    int s = 0;
    for (int i = 0; i < n; i++) s += arr[i];
    return s;
}
```

对比：`-O0`、`-O1`、`-O2`、`-O3` 的输出差异。

### 实验 2：本地 objdump 分析

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build

# 编译映射文件（-O0 最直白）
g++ -O0 -g -c ../module01_asm_basics/phase03_cpp_to_asm/mappings.cpp -o mappings_O0.o

# 查看汇编
objdump -d -M intel mappings_O0.o

# 对比 -O2
g++ -O2 -c ../module01_asm_basics/phase03_cpp_to_asm/mappings.cpp -o mappings_O2.o
objdump -d -M intel mappings_O2.o
```

### 实验 3：验证 vtable 布局

```bash
# 用 GDB 查看 vtable 地址
gdb ./phase03_test
(gdb) break make_sound
(gdb) run --gtest_filter='CppToAsm.VirtualDispatch'

# 查看 Dog 对象的内存布局
(gdb) p dog
(gdb) x/2gx &dog         # 查看对象前16字节（vtable指针 + id）
(gdb) info vtbl dog       # GDB 直接显示 vtable 内容
(gdb) x/4gx *(void**)&dog # 查看 vtable 内容（前4个条目）
```

### 实验 4：测量虚函数调用开销

```bash
# 写一个简单 benchmark
cat > /tmp/virt_bench.cpp << 'EOF'
#include <chrono>
#include <cstdio>

struct Base { virtual int f() { return 1; } };
struct Child : Base { int f() override { return 2; } };

__attribute__((noinline)) int virtual_call(Base* p) { return p->f(); }
__attribute__((noinline)) int direct_call(Child* p) { return p->f(); }

int main() {
    Child c;
    const int N = 100000000;
    auto t0 = std::chrono::high_resolution_clock::now();
    volatile int sum = 0;
    for (int i = 0; i < N; i++) sum += virtual_call(&c);
    auto t1 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) sum += direct_call(&c);
    auto t2 = std::chrono::high_resolution_clock::now();
    printf("virtual: %.2f ns/call\n",
           std::chrono::duration<double,std::nano>(t1-t0).count()/N);
    printf("direct:  %.2f ns/call\n",
           std::chrono::duration<double,std::nano>(t2-t1).count()/N);
}
EOF
g++ -O2 -o /tmp/virt_bench /tmp/virt_bench.cpp && /tmp/virt_bench
```

### 实验 5：查看跳转表

```bash
objdump -d -M intel phase03_test | grep -A 50 "<day_name>"
# 找跳转表指令: jmp [rax + rdi*8] 之类
# 然后找 .rodata 段中连续的地址列表
```

---

## 十一、延伸阅读

- [Matt Godbolt: What Has My Compiler Done for Me Lately?](https://cppcon2017.sched.com/event/BguY)（CppCon 2017）
- [Compiler Explorer (godbolt.org)](https://godbolt.org)
- [Agner Fog: Optimizing C++](https://www.agner.org/optimize/optimizing_cpp.pdf)
- [Abseil: C++ Performance Tips — Virtual Functions](https://abseil.io/tips/49)
- Intel SDM Vol. 2 — Instruction Set Reference（各指令的精确语义）
- [Data-Oriented Design (DOD)](https://www.dataorienteddesign.com/dodmain/) — 结构体布局优化的系统化方法
