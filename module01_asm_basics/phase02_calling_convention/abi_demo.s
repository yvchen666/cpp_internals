# phase02 abi_demo.s — System V AMD64 ABI 调用约定演示
# 详细展示函数序言/尾声、参数传递、栈帧布局

.intel_syntax noprefix
.text

# ============================================================
# 调用约定速查:
#   整数/指针参数: RDI, RSI, RDX, RCX, R8, R9 (前6个)
#   超过6个: 从右向左压栈（调用方负责清栈）
#   浮点参数:  XMM0-XMM7
#   返回值:    RAX (整数/指针), XMM0 (浮点)
#   Caller-saved (调用者保存): RAX,RCX,RDX,RSI,RDI,R8,R9,R10,R11
#   Callee-saved (被调者保存): RBX,RBP,R12,R13,R14,R15
# ============================================================

# ============================================================
# int sum6(int a, int b, int c, int d, int e, int f)
# 所有参数都在寄存器中 (≤6个)
# ============================================================
.global sum6
sum6:
    # 序言: 这个函数不需要栈帧，参数都在寄存器
    # edi=a, esi=b, edx=c, ecx=d, r8d=e, r9d=f
    mov  eax, edi
    add  eax, esi
    add  eax, edx
    add  eax, ecx
    add  eax, r8d
    add  eax, r9d
    ret

# ============================================================
# int sum8(int a,b,c,d,e,f,g,h) — 超过6个参数，后两个在栈上
#
# 调用方在调用前的栈布局:
#   [rsp+8]  = g  (第7个参数)
#   [rsp+16] = h  (第8个参数)
#   [rsp+0]  = return address (call 指令压入)
# ============================================================
.global sum8
sum8:
    # 序言：建立标准栈帧（方便访问栈上参数）
    push rbp               # 保存调用方的帧指针
    mov  rbp, rsp          # 建立新栈帧: rbp = rsp
    # 现在栈布局:
    #   [rbp+0]  = 旧rbp
    #   [rbp+8]  = return address
    #   [rbp+16] = g (第7个参数)
    #   [rbp+24] = h (第8个参数)
    # 注意: push rbp 使 rsp 减8，再加上call压入的return address
    # 所以参数7在 [rbp+16], 参数8在 [rbp+24]

    mov  eax, edi          # a
    add  eax, esi          # +b
    add  eax, edx          # +c
    add  eax, ecx          # +d
    add  eax, r8d          # +e
    add  eax, r9d          # +f
    add  eax, [rbp+16]     # +g  (从栈读取第7个参数)
    add  eax, [rbp+24]     # +h  (从栈读取第8个参数)

    # 尾声: 恢复栈帧
    pop  rbp               # 恢复调用方帧指针
    ret                    # 返回 (调用方不需要清理栈上参数!)

# ============================================================
# long stack_frame_demo(int x) — 展示完整栈帧+局部变量
#
# 等价 C 代码:
#   long stack_frame_demo(int x) {
#       long a = x * 2#
#       long b = x + 10#
#       return a * b#
#   }
# ============================================================
.global stack_frame_demo
stack_frame_demo:
    # 序言: 建立栈帧，分配局部变量空间
    push rbp               # 保存旧帧指针
    mov  rbp, rsp          # rbp = rsp (帧基址)
    sub  rsp, 16           # 分配 16 字节局部变量空间
                           # (需要 16 字节对齐)
    # 栈帧布局:
    #  rbp+8  : return address
    #  rbp+0  : saved rbp
    #  rbp-8  : long a
    #  rbp-16 : long b
    #  (rsp = rbp - 16)

    # long a = x * 2
    movsx rax, edi         # rax = (long)x (符号扩展32→64)
    imul  rax, rax, 2      # rax = x * 2
    mov   [rbp-8], rax     # a = rax

    # long b = x + 10
    movsx rax, edi
    add   rax, 10
    mov   [rbp-16], rax    # b = rax

    # return a * b
    mov   rax, [rbp-8]     # rax = a
    imul  rax, [rbp-16]    # rax = a * b

    # 尾声
    mov   rsp, rbp         # 恢复栈指针（释放局部变量空间）
    pop   rbp              # 恢复帧指针
    ret

# ============================================================
# 红区(Red Zone)演示: 叶函数可以使用 [rsp-128] 到 [rsp-1]
# 而无需修改 rsp（信号处理不会破坏这个区域）
# ============================================================
.global red_zone_demo
red_zone_demo:
    # 这是叶函数(不调用其他函数)，可以使用红区
    # 无需 push rbp / sub rsp
    mov  [rsp-8],  rdi     # 将参数暂存到红区（rsp未修改）
    mov  [rsp-16], rdi
    mov  rax, [rsp-8]      # 从红区读回
    add  rax, [rsp-16]     # rax = x + x = 2x
    ret
