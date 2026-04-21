# phase01 basics.s — x86-64 汇编基础演示
# 编译: g++ -c basics.s -o basics.o
# Intel 语法，每条指令都有详细注释

.intel_syntax noprefix
.text

# ============================================================
# int add_two(int a, int b)
# 参数: edi=a, esi=b  返回值: eax
# ============================================================
.global add_two
add_two:
    # 函数序言（这个函数太简单，编译器通常不建立栈帧）
    mov  eax, edi          # eax = a  (返回值寄存器)
    add  eax, esi          # eax += b  (设置 ZF/SF/OF/CF 等标志)
    ret                    # 返回，rax 中存有结果

# ============================================================
# int arithmetic_demo(int x)  — 演示各种算术指令
# 返回: x*x + x*2 - 1
# ============================================================
.global arithmetic_demo
arithmetic_demo:
    # edi = x
    mov  eax, edi          # eax = x
    imul eax, edi          # eax = x * x  (有符号乘法，结果在eax)
    lea  ecx, [edi*2]      # ecx = x*2   (lea 用于乘以小常数，比imul快)
    add  eax, ecx          # eax = x*x + x*2
    sub  eax, 1            # eax -= 1
    ret

# ============================================================
# long bitops_demo(long x) — 演示位操作
# 返回: ((x << 3) | (x >> 61)) & 0xFF   (循环左移3位，取低8位)
# ============================================================
.global bitops_demo
bitops_demo:
    # rdi = x
    mov  rax, rdi          # rax = x
    mov  rcx, rdi          # rcx = x (保存副本)
    shl  rax, 3            # rax <<= 3  (逻辑左移)
    shr  rcx, 61           # rcx >>= 61 (逻辑右移，保留最高3位)
    or   rax, rcx          # rax |= rcx  (合并 = 循环左移3位)
    and  rax, 0xFF         # rax &= 0xFF (保留低8位)
    ret

# ============================================================
# int loop_sum(int n) — 演示循环：返回 1+2+...+n
# ============================================================
.global loop_sum
loop_sum:
    # edi = n
    xor  eax, eax          # eax = 0  (sum，用 xor 清零比 mov eax,0 快)
    xor  ecx, ecx          # ecx = 0  (i=0)
    test edi, edi          # edi & edi → 设置 ZF（检查 n 是否为0）
    jle  .loop_done        # if n <= 0, skip loop
.loop_top:
    inc  ecx               # i++
    add  eax, ecx          # sum += i
    cmp  ecx, edi          # ecx - edi → 设置 flags
    jl   .loop_top         # if i < n, continue
.loop_done:
    ret

# ============================================================
# int max3(int a, int b, int c) — 演示条件移动(cmov)
# 返回三者最大值，无分支实现
# ============================================================
.global max3
max3:
    # edi=a, esi=b, edx=c
    # 先找 a,b 中的较大值
    cmp  edi, esi          # a - b，设置标志
    cmovl edi, esi         # if a < b: edi = b  (conditional move，无分支!)
    # 现在 edi = max(a,b)，再与 c 比较
    cmp  edi, edx          # max(a,b) - c
    cmovl edi, edx         # if max(a,b) < c: edi = c
    mov  eax, edi          # 返回值
    ret

# ============================================================
# int addressing_modes_demo(int* arr, int i) — 演示寻址模式
# 返回: arr[i] + arr[0] + 100
# ============================================================
.global addressing_modes_demo
addressing_modes_demo:
    # rdi = arr (指针), esi = i
    # 基址+索引*比例 寻址: arr[i] = *(arr + i*4)
    mov  eax, [rdi + rsi*4]   # eax = arr[i]  (SIB 寻址)

    # 直接间接寻址: arr[0] = *arr
    add  eax, [rdi]            # eax += arr[0]  (间接寻址)

    # 立即数
    add  eax, 100              # eax += 100  (立即数)
    ret

# ============================================================
# void swap(int* a, int* b) — 演示内存操作
# ============================================================
.global swap_ints
swap_ints:
    # rdi = a, rsi = b
    mov  eax, [rdi]        # eax = *a  (加载a的值)
    mov  ecx, [rsi]        # ecx = *b  (加载b的值)
    mov  [rdi], ecx        # *a = b的值
    mov  [rsi], eax        # *b = a的值
    ret

# ============================================================
# long factorial(int n) — 演示递归（尾递归）
# 注意：递归调用需要保存/恢复寄存器
# ============================================================
.global factorial
factorial:
    # edi = n
    cmp  edi, 1
    jle  .base_case        # if n <= 1, return 1
    # 保存 n（因为递归调用会覆盖 edi）
    push rbx               # callee-saved 寄存器，必须保存
    mov  ebx, edi          # ebx = n
    dec  edi               # n-1
    call factorial         # rax = factorial(n-1)
    imul rax, rbx          # rax = n * factorial(n-1)
    pop  rbx               # 恢复 rbx
    ret
.base_case:
    mov  eax, 1
    ret
