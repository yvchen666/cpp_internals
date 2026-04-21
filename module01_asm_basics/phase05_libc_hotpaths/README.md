# Phase 05 — libc 热点函数手写优化

> **核心问题**：`strlen`/`memcpy`/`memset`/`strcmp` 这些看似简单的函数，为什么 glibc 的版本比朴素实现快 10-50 倍？
> 本阶段通过手写汇编实现，系统地理解底层字符串操作的优化层次。

---

## 一、为什么 libc 函数值得深入研究？

这 4 个函数在任何程序中的调用次数都极高：

- 每次字符串比较 → `strcmp` / `memcmp`
- 每次结构体拷贝、堆分配初始化 → `memcpy` / `memset`
- 每次 `printf` / `strlen` 调用 → `strlen`

即使单次调用只能快 5ns，乘以每秒数百万次调用，累计收益显著。

这些函数的优化策略代表了几乎所有底层内存操作优化的共同原则：
**按最宽的数据宽度操作，充分利用 SIMD，处理对齐。**

---

## 二、朴素实现 vs 优化实现的性能对比

| 函数 | 朴素实现（逐字节） | 8字节优化 | glibc（SSE2/AVX2）|
|------|-----------------:|----------:|------------------:|
| `strlen(43字节字符串)` | ~43 cycle | ~6 cycle | ~3 cycle |
| `memcpy(1KB)` | ~1024 cycle | ~128 cycle | ~10 cycle |
| `memset(1KB)` | ~1024 cycle | ~128 cycle | ~8 cycle |
| `strcmp(匹配,10字节)` | ~10 cycle | — | ~2 cycle |

（以上为近似值，实际取决于 CPU 和 cache 状态）

---

## 三、`strlen` — 查找字符串末尾

### 3.1 朴素实现（本阶段代码）

```asm
; size_t my_strlen(const char* s)  — 逐字节扫描
; 参数: rdi = s
; 返回: rax = 长度
my_strlen:
    xor  rax, rax          ; rax = 0（偏移量/计数器）
.strlen_loop:
    cmp  byte ptr [rdi + rax], 0   ; 比较 s[rax] 与 '\0'
    je   .strlen_done      ; 找到 '\0'，退出
    inc  rax               ; rax++
    jmp  .strlen_loop
.strlen_done:
    ret                    ; 返回 rax = 长度
```

**性能分析**：每次循环处理 1 字节，对于 43 字节字符串需要约 43 次循环迭代。每次迭代含：1次内存读、1次比较、2次跳转，约 3-5 个时钟周期。总计 ~150 cycle。

### 3.2 8字节优化思路

```
核心思想：用 SWAR（SIMD Within A Register）技术，一次检测 8 个字节中是否有 '\0'
```

**检测 8 字节中是否含零字节的数学技巧**：

```c
// 公式：((x - 0x0101010101010101) & ~x & 0x8080808080808080) != 0
// 等价于：8字节整数 x 中是否含有值为 0 的字节
//
// 原理推导：
// 对每个字节 b:
//   若 b == 0:   b - 1 = 0xFF，与 ~b = 0xFF，与 0x80 = 0x80（置位）
//   若 b == 1:   b - 1 = 0x00，~b = 0xFE，与 0x80 = 0x00（不置位）
//   若 b > 127:  b - 1 有借位影响，需要 ~x 的高位配合筛选
//   若 b > 0 且 b < 128: b-1 < 0x80, ~b 高位为0, 结果为0

uint64_t has_zero_byte(uint64_t x) {
    return ((x - 0x0101010101010101ULL) & ~x & 0x8080808080808080ULL);
}
// 若返回值非零，则 x 中含有零字节
```

### 3.3 glibc 的实际策略

glibc `strlen` 在 x86-64 上使用 **SSE2/AVX2 版本**：

```
策略：
1. 对齐到 16/32 字节边界（处理前缀不对齐的字节）
2. 用 pcmpeqb（16字节并行比较）或 vpcmpeqb（32字节）
   每次比较 16/32 字节与全零 xmm 寄存器
3. pmovmskb 提取比较结果的 mask（每字节1位）
4. 用 bsf 找到第一个 1 的位置 = '\0' 的偏移
5. 处理末尾不足 16/32 字节的尾部

glibc SSE2 strlen 伪代码（简化）:
    xorpd  xmm0, xmm0          ; xmm0 = 16字节零
    ; 对齐到16字节边界，处理前缀...
.loop:
    movdqu xmm1, [rdi]         ; 加载16字节
    pcmpeqb xmm1, xmm0         ; 对比16字节：xmm1[i] = (s[i] == 0) ? 0xFF : 0
    pmovmskb eax, xmm1         ; eax = 16位掩码，每位对应一字节
    test    eax, eax            ; 有零字节吗？
    jnz    .found_zero          ; 找到，计算偏移
    add    rdi, 16              ; 前进16字节
    jmp    .loop
.found_zero:
    bsf    eax, eax             ; 最低位1的位置 = 第一个零字节位置
    ; return (rdi - original_start + eax)
```

---

## 四、`memcpy` — 内存拷贝

### 4.1 分段优化实现（本阶段代码）

```asm
; void* my_memcpy(void* dst, const void* src, size_t n)
; 策略: 先按 8 字节拷贝大块，再按字节处理尾部
; 参数: rdi=dst, rsi=src, rdx=n
my_memcpy:
    mov  rax, rdi          ; 保存 dst 用于返回值

    mov  rcx, rdx
    shr  rcx, 3            ; rcx = n / 8（qword 数量）
    jz   .memcpy_bytes     ; 不足8字节，直接按字节处理

.memcpy_qword:
    mov  r8, [rsi]         ; 从 src 读 8 字节
    mov  [rdi], r8         ; 写入 dst
    add  rsi, 8            ; src += 8
    add  rdi, 8            ; dst += 8
    dec  rcx
    jnz  .memcpy_qword     ; 循环

.memcpy_bytes:
    mov  rcx, rdx
    and  rcx, 7            ; rcx = n % 8（剩余字节数）
    jz   .memcpy_done

.memcpy_byte_loop:
    movzx r8d, byte ptr [rsi]
    mov  [rdi], r8b
    inc  rsi
    inc  rdi
    dec  rcx
    jnz  .memcpy_byte_loop

.memcpy_done:
    ret
```

**性能分析**：相比逐字节，吞吐量提升 8 倍（每次循环处理 8 字节）。但还有很大改进空间。

### 4.2 `rep movsb` — 硬件加速

现代 x86 CPU（Ivy Bridge+）对 `rep movsb` 有专门的微码优化，实际上内部使用 SIMD 执行：

```asm
; rep movsb：将 [rsi] 处的 rcx 字节复制到 [rdi]
; 每次复制后 rdi++ rsi++ rcx--，直到 rcx=0
; 方向由 EFLAGS 的 DF 位控制（0=向前，CLD 指令清除）

fast_memcpy:
    mov  rax, rdi    ; 保存 dst
    mov  rcx, rdx    ; rcx = n（字节数）
    cld              ; 确保方向=向前（通常已经是）
    rep  movsb       ; 硬件批量复制
    ret
```

在 Intel IvyBridge 以后的 CPU，`rep movsb` 经过 ERMSB（Enhanced REP MOVSB）优化：
- 对于 > 64 字节且对齐的情况，内部使用 SSE/AVX 批量复制
- 性能接近手写 SSE2 版本

### 4.3 性能层次

```
性能从低到高:
逐字节 (rep stosb 旧实现)
   ↓ 8x
8字节/迭代 (本阶段实现)
   ↓ 2-4x
rep movsb (现代CPU的硬件优化版)
   ↓ 1.5-3x
手写 SSE2: movdqu 加载/存储 16字节
   ↓ 1.5-2x
手写 AVX2: vmovdqu 加载/存储 32字节
   ↓ ~1.3x
手写 AVX-512: 64字节/迭代
   ↓ ~1.2x
NT stores (non-temporal): 绕过 cache，避免污染 L1/L2 (适合大块复制)
```

---

## 五、`memset` — 内存填充

### 5.1 `rep stosb` 实现（本阶段代码）

```asm
; void* my_memset(void* dst, int c, size_t n)
; 参数: rdi=dst, esi=c（低8位有效）, rdx=n
my_memset:
    mov  rax, rdi          ; 保存 dst（返回值）
    mov  al, sil           ; al = (uint8_t)c（取低8位）
    mov  rcx, rdx          ; rcx = n
    ; rep stosb: [rdi] = al, rdi++, rcx--，重复 rcx 次
    rep  stosb             ; 逐字节填充
    ; 注意：rep stosb 结束后 rdi 指向填充区末尾+1
    mov  rax, rdi
    sub  rax, rdx          ; rax = original dst = rdi_after - n
    ret
```

### 5.2 广播字节到 64-bit 寄存器

如果用 64-bit 写操作（`rep stosq`），需要先把单字节 c 广播到 8 字节：

```asm
; 把 AL 广播到 RAX 的全部 8 字节（即 c → 0xcccccccccccccccc）
movzx eax, al         ; eax = c（清空高位）

; 方法1：逐步扩展
mov   ah, al          ; ax = 0xcc00 | c （al=c, ah=c）
movzx eax, ax         ; eax = 0x0000cccc
imul  eax, eax, 0x10001 ; eax = 0xcccccccc（c广播到4字节）
; 实际上 imul 广播到32位有效位，但这个乘法不太对...

; 方法2（更清晰）：
movzx eax, al         ; eax = c
imul  rax, rax, 0x0101010101010101  ; rax = c 广播到 8 字节
; 但这要求 c 能表示为8字节广播...

; 方法3（最常见的编译器输出）：
movzx eax, al
mov   rcx, 0x0101010101010101
imul  rax, rcx        ; rax = c * 0x0101... = 每字节都是c

; 方法4：用 SSSE3/AVX2（glibc 实际做法）
; pxor xmm0, xmm0
; pinsrb xmm0, eax, 0  ; 插入 1 字节
; pshufb xmm0, xmm_zero  ; 广播到16字节
; 然后用 movdqu 每次存储 16 字节
```

### 5.3 `rep stosb` 的性能特性

| 场景 | `rep stosb` 性能 | 手写 AVX2 性能 |
|------|----------------|----------------|
| < 64 字节 | 很快（微码优化少量字节特化）| 开销大（设置代价高）|
| 64B-4KB | 快（ERMSB 启动） | 略快 |
| > 4KB 对齐 | 接近理论内存带宽 | 相当 |
| > 4KB + Non-temporal | rep stosb 不支持 NT | NT 写绕过 cache，适合大块 |

---

## 六、`strcmp` — 字符串比较

### 6.1 逐字节实现（本阶段代码）

```asm
; int my_strcmp(const char* s1, const char* s2)
; 返回: 0 相等, <0 s1<s2, >0 s1>s2
my_strcmp:
.strcmp_loop:
    movzx eax, byte ptr [rdi]   ; eax = *s1（零扩展到32位）
    movzx ecx, byte ptr [rsi]   ; ecx = *s2
    test  al, al                ; *s1 == '\0'?
    jz    .strcmp_end           ; s1 结束，此时 eax=0，下面的 sub 返回正确结果
    cmp   al, cl                ; *s1 == *s2?
    jne   .strcmp_end           ; 不相等，退出
    inc   rdi                   ; s1++
    inc   rsi                   ; s2++
    jmp   .strcmp_loop
.strcmp_end:
    sub   eax, ecx              ; 返回 *s1 - *s2（差值）
    ret

; 注意：当 s1 结束时（eax=0, ecx=s2当前字符）
;   若 s2 也结束（ecx=0）：返回 0（相等）
;   若 s2 未结束（ecx!=0）：返回负数（s1 < s2，因为 s1 短）
```

### 6.2 返回值语义

`strcmp` 返回值的符号表示关系：

| 返回值 | 含义 | 典型值 |
|--------|------|--------|
| 0 | s1 == s2 | 0 |
| < 0 | s1 < s2（字典序）| `*s1 - *s2`（负数）|
| > 0 | s1 > s2 | `*s1 - *s2`（正数）|

注意：标准只保证符号，不保证具体值，不要假设返回 ±1。

### 6.3 glibc SSE4.2 优化

glibc 使用 SSE4.2 的 `pcmpestri`/`pcmpistrz` 指令进行字符串比较：

```asm
; SSE4.2 字符串比较（简化示意）
.strcmp_sse42:
    ; 加载 16 字节
    movdqu xmm0, [rdi]
    movdqu xmm1, [rsi]
    ; pcmpistrz: 比较两个16字节字符串，检测零终止符
    ; 同时比较内容和位置
    pcmpistrz xmm0, xmm1, 0x18   ; 字节比较，等于，返回最小位置
    ; 如果找到差异或终止符，ZF/CF 等标志告知结果
    jnz  .found_diff
    add  rdi, 16
    add  rsi, 16
    jmp  .strcmp_sse42
```

---

## 七、对齐对性能的影响

### 7.1 对齐的重要性

```
对齐访问（地址是访问宽度的整数倍）:
  - 单次总线事务完成
  - 不跨越 cache line 边界（64字节边界）

未对齐访问:
  - x86 允许（不同于 ARM）但有开销
  - 如果跨越 cache line 边界，需要两次读取
  - SSE 指令: movaps（要求16字节对齐）vs movdqu（不要求）
```

### 7.2 对齐对 memcpy 性能的测量

```
对齐vs未对齐 (memcpy 1KB):
  src 对齐  dst 对齐  → 最快（约1.0x基准）
  src 不对齐 dst 对齐  → 约 1.1x 慢
  src 对齐  dst 不对齐  → 约 1.2x 慢
  两者都不对齐         → 约 1.3x 慢
  两者都不对齐且跨 cache line → 约 1.5x 慢
```

### 7.3 glibc memcpy 的对齐处理

```
glibc memcpy 典型实现策略（简化）:
1. 对于 n < 阈值（约 16-32字节）：特化的小块复制代码
2. 对齐 dst 到 16/32 字节边界：
   - 先用非对齐加载复制 (16 - (dst % 16)) 个字节
   - 现在 dst 是对齐的
3. 主循环：用对齐存储（movdqa/vmovdqa）复制
   - 为什么 dst 对齐比 src 对齐更重要？因为写操作的对齐要求更严格
4. 处理尾部不足一个向量宽度的数据

高级优化（超大块）:
- 使用 Non-Temporal stores（movntdq）绕过 cache
- prefetchnta 预取源数据（提前把数据放入 L1）
- 阈值通常是 L1 cache 大小的一半（约 16KB）
```

---

## 八、SIMD 在 libc 函数中的应用

### 8.1 SSE2 基础（glibc 最低要求）

```asm
; 用 SSE2 实现 memset（设置16字节为同一值）
; 假设 rdi=dst, al=fill_byte, rdx=n

; 广播1字节到 xmm0 的所有 16 字节
movd     xmm0, eax            ; xmm0 低32位 = al（其余为0）
punpcklbw xmm0, xmm0          ; 字节→字广播：xmm0 = 01020304...
punpcklwd xmm0, xmm0          ; 字→双字广播
pshufd   xmm0, xmm0, 0        ; 双字→四字广播（全部16字节都是 al）

; 然后16字节为单位填充
movdqu [rdi], xmm0            ; 写16字节（不要求对齐）
add    rdi, 16
sub    rdx, 16
jnz    .loop                  ; 直到 rdx <= 0
```

### 8.2 AVX2（glibc 现代版本）

```asm
; 32字节/迭代（AVX2, 需要 CPU 支持 AVX2 特性）
vpbroadcastb ymm0, eax        ; 广播1字节到 ymm0 的全部32字节（1条指令！）

.loop:
vmovdqu [rdi], ymm0           ; 写32字节
add     rdi, 32
sub     rdx, 32
jnz     .loop
```

### 8.3 实际的 glibc 多版本分发

glibc 在运行时根据 CPU 特性**动态选择最优实现**：

```
glibc strlen 函数的版本矩阵：
  基础版（无 SIMD）    → 兼容所有 x86-64
  SSE2 版              → 2001年后 CPU 均支持
  SSE4.2 版            → Intel Sandy Bridge+
  AVX2 版              → Intel Haswell+ / AMD Zen+
  AVX-512 版（实验性） → Intel Skylake-X+

选择机制（ifunc）：
  - 程序第一次调用 strlen 时，glibc 检查 CPUID
  - 选择最优版本，重写函数指针
  - 后续调用直接跳转到最优版本（零开销）
```

---

## 九、性能测量：我们的实现 vs glibc

本阶段的 bench.cpp 对 43 字节字符串（"The quick brown fox jumps over the lazy dog"）进行 100 万次 strlen 测量：

```
预期结果（典型 x86-64 机器）:
  my_strlen: 约 40-80 ns（逐字节，43次循环）
  glibc strlen: 约 5-15 ns（SSE2/AVX2 优化版）
  比例: 约 5-15x 差距
```

```bash
# 实际测量：
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase05_test --gtest_filter='MyLibc.StrlenBench'
```

---

## 十、关键规则速记

```
┌──────────────────────────────────────────────────────────────┐
│  libc 热点函数优化原则                                        │
│                                                              │
│  1. 处理粒度：越宽越快                                        │
│     逐字节 < 逐8字节 < SSE2(16B) < AVX2(32B) < AVX-512(64B) │
│                                                              │
│  2. 对齐很重要                                                │
│     对齐到 cache line（64B）边界，减少跨 cache line 访问       │
│     dst 对齐比 src 对齐更重要（写操作）                       │
│                                                              │
│  3. rep 指令在现代 CPU 上有硬件优化                           │
│     rep stosb / rep movsb 内部使用 ERMSB（Enhanced REP）     │
│     小数据（<64B）特别快，大数据接近 SIMD 性能               │
│                                                              │
│  4. SWAR 技术（SIMD Within A Register）                      │
│     不用 SIMD 也能一次处理 8 字节（用位运算检测零字节）        │
│                                                              │
│  5. glibc 使用 CPU 特性检测 + ifunc 动态分发                  │
│     程序加载时选择最优版本，零运行时开销                       │
│                                                              │
│  6. Non-Temporal Store（大块复制时）                          │
│     movntdq / vmovntdq：写直接到内存，不污染 L1/L2 cache     │
│     适合复制数据量 > LLC（Last Level Cache）大小的场景        │
└──────────────────────────────────────────────────────────────┘
```

---

## 十一、常见陷阱

### 陷阱 1：my_memset 的返回值 bug（代码中实际存在）

```asm
; my_memset 代码中有一个微妙的 bug/特性：
my_memset:
    mov  rax, rdi          ; 保存 dst

    mov  al, sil           ; al = c（这里覆盖了 rax 的低8位！）
    ; 注意：mov al, sil 会修改 rax 的低8位
    ; 而 rax 本来存的是 dst 指针
    ; 这在 64-bit 模式下是错误的（如果 dst 的低字节非零）

    ; ... rep stosb ...

    ; 所以后面才需要重新计算：
    mov  rax, rdi          ; rep stosb 之后 rdi 指向末尾+1
    sub  rax, rdx          ; rax = (dst+n) - n = dst（恢复原始 dst）
    ret

; 更健壮的写法：用独立寄存器保存 dst
my_memset_correct:
    mov  r11, rdi          ; r11 = dst（不影响 rax）
    movzx eax, sil         ; al = c
    mov  rcx, rdx          ; rcx = n
    rep  stosb
    mov  rax, r11          ; rax = original dst
    ret
```

### 陷阱 2：`rep stosb` vs `rep stosq` 的方向

```asm
; rep stosb 每次写 1 字节，rdi += 1
; rep stosw 每次写 2 字节，rdi += 2
; rep stosd 每次写 4 字节，rdi += 4
; rep stosq 每次写 8 字节，rdi += 8

; 如果使用 rep stosq，必须先把1字节广播到8字节！
; 广播 AL → RAX（让 RAX 的每个字节都等于 AL）
movzx eax, al           ; 清除高位
imul  rax, rax, 0x0101010101010101  ; 广播
```

### 陷阱 3：短路 strcmp 的边界

```cpp
// strcmp 必须正确处理两字符串长度不同的情况：
// "ab" vs "abc"：在 i=2 时，s1[2]='\0', s2[2]='c'
// 返回 '\0' - 'c' = -99（负数，正确：ab < abc）

// 陷阱：用 memcmp 代替 strcmp 时，必须知道两者长度
// memcmp 不处理 '\0' 终止符，比的是固定长度字节
```

### 陷阱 4：未对齐访问的 segfault

```asm
; SSE 对齐加载指令：要求地址 16 字节对齐
movaps xmm0, [rdi]   ; 如果 rdi % 16 != 0，产生 #GP 异常！

; 安全的非对齐版本（性能略差）:
movdqu xmm0, [rdi]   ; 允许非对齐

; 现代 CPU（Nehalem+）上 movdqu 与 movdqa 性能相近（对齐时）
```

---

## 十二、实验

### 实验 1：运行正确性和基准测试

```bash
cd /home/aoi/AWorkSpace/cpp_internals/build
./phase05_test                              # 运行所有测试
./phase05_test --gtest_filter='MyLibc.StrlenBench'  # 只跑 bench
```

### 实验 2：用 objdump 观察 rep 指令

```bash
objdump -d -M intel phase05_test | grep -A 20 "<my_memset>"
objdump -d -M intel phase05_test | grep -A 20 "<my_memcpy>"
```

### 实验 3：观察 glibc 的实际汇编

```bash
# 找到 glibc strlen 的位置
nm -D /lib/x86_64-linux-gnu/libc.so.6 | grep strlen
# 反汇编 glibc strlen
objdump -d /lib/x86_64-linux-gnu/libc.so.6 | grep -A 100 "<strlen>"
# 或用 gdb
gdb -batch -ex "disas /r strlen" /lib/x86_64-linux-gnu/libc.so.6
```

### 实验 4：SIMD memset 实现

```bash
cat > /tmp/simd_memset.cpp << 'EOF'
#include <immintrin.h>
#include <cstring>
#include <chrono>
#include <cstdio>

void* sse2_memset(void* dst, int c, size_t n) {
    __m128i val = _mm_set1_epi8((char)c);  // 广播到16字节
    char* p = (char*)dst;
    size_t i = 0;
    for (; i + 16 <= n; i += 16)
        _mm_storeu_si128((__m128i*)(p+i), val);
    for (; i < n; i++)
        p[i] = (char)c;
    return dst;
}

int main() {
    const int N = 1000000;
    char buf[1024];
    using ns = std::chrono::duration<double, std::nano>;

    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) memset(buf, 0xAB, sizeof(buf));
    auto t1 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) sse2_memset(buf, 0xAB, sizeof(buf));
    auto t2 = std::chrono::high_resolution_clock::now();

    printf("glibc memset: %.2f ns/call\n", ns(t1-t0).count()/N);
    printf("sse2 memset:  %.2f ns/call\n", ns(t2-t1).count()/N);
}
EOF
g++ -O2 -msse4.2 -o /tmp/simd_memset /tmp/simd_memset.cpp && /tmp/simd_memset
```

### 实验 5：测量对齐影响

```bash
cat > /tmp/align_test.cpp << 'EOF'
#include <cstring>
#include <chrono>
#include <cstdio>

int main() {
    alignas(64) char src[2048];
    alignas(64) char dst[2048];
    const int N = 1000000;
    const int LEN = 1024;
    using ns = std::chrono::duration<double, std::nano>;

    // 对齐拷贝
    auto t0 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) memcpy(dst, src, LEN);
    auto t1 = std::chrono::high_resolution_clock::now();

    // 1字节偏移（非对齐）
    auto t2 = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < N; i++) memcpy(dst+1, src+1, LEN);
    auto t3 = std::chrono::high_resolution_clock::now();

    printf("aligned:   %.2f ns\n", ns(t1-t0).count()/N);
    printf("unaligned: %.2f ns\n", ns(t3-t2).count()/N);
}
EOF
g++ -O2 -o /tmp/align_test /tmp/align_test.cpp && /tmp/align_test
```

---

## 十三、延伸阅读

- [glibc 源码：sysdeps/x86_64/strlen.S](https://sourceware.org/git/?p=glibc.git;a=blob;f=sysdeps/x86_64/multiarch/strlen-avx2.S)
- [Agner Fog: Optimizing Subroutines in Assembly Language](https://www.agner.org/optimize/optimizing_assembly.pdf) — 第17章：字符串处理
- [What is the efficient way to count set bits at a position or lower?](https://stackoverflow.com/a/109025) — SWAR 技术
- [ERMSB: Enhanced REP MOVSB/STOSB](https://www.intel.com/content/www/us/en/developer/articles/technical/memcpy-performance-on-x86-64.html)
- [Daniel Lemire: Quickly checking whether a string needs escaping](https://lemire.me/blog/2018/09/07/avoiding-branch-mispredictions-in-string-comparisons/)
- [Intel Intrinsics Guide](https://www.intel.com/content/www/us/en/docs/intrinsics-guide/index.html) — SIMD 内置函数完整参考
