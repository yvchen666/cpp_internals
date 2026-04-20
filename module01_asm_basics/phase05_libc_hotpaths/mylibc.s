; phase05 mylibc.s — 手写 libc 热点函数
; 演示 strlen/memcpy/memset/strcmp 的汇编实现

.intel_syntax noprefix
.text

; ============================================================
; size_t my_strlen(const char* s)
; 策略: 逐字节扫描，查找 '\0'
; 参数: rdi = s
; 返回: rax = 字符串长度（不含\0）
; ============================================================
.global my_strlen
my_strlen:
    xor  rax, rax          ; rax = 0 (计数器/偏移量)
.strlen_loop:
    cmp  byte ptr [rdi + rax], 0   ; 比较 s[rax] 与 '\0'
    je   .strlen_done      ; 找到 '\0'，退出
    inc  rax               ; rax++
    jmp  .strlen_loop
.strlen_done:
    ret                    ; 返回 rax = 长度

; ============================================================
; void* my_memcpy(void* dst, const void* src, size_t n)
; 策略: 先按8字节拷贝，剩余按字节拷贝
; 参数: rdi=dst, rsi=src, rdx=n
; 返回: rax=dst (与 libc 约定一致)
; ============================================================
.global my_memcpy
my_memcpy:
    mov  rax, rdi          ; 保存 dst 用于返回值
    ; 处理 n/8 个 qword
    mov  rcx, rdx
    shr  rcx, 3            ; rcx = n / 8
    jz   .memcpy_bytes     ; 如果 < 8 字节，直接按字节处理
.memcpy_qword:
    mov  r8, [rsi]         ; 读8字节
    mov  [rdi], r8         ; 写8字节
    add  rsi, 8
    add  rdi, 8
    dec  rcx
    jnz  .memcpy_qword
.memcpy_bytes:
    ; 处理剩余 n%8 字节
    mov  rcx, rdx
    and  rcx, 7            ; rcx = n % 8
    jz   .memcpy_done
.memcpy_byte_loop:
    movzx r8d, byte ptr [rsi]
    mov  [rdi], r8b
    inc  rsi
    inc  rdi
    dec  rcx
    jnz  .memcpy_byte_loop
.memcpy_done:
    ret                    ; rax 仍然是原始 dst

; ============================================================
; void* my_memset(void* dst, int c, size_t n)
; 策略: 用 rep stosb（串操作指令）
; 参数: rdi=dst, esi=c, rdx=n
; ============================================================
.global my_memset
my_memset:
    mov  rax, rdi          ; 保存返回值
    ; rep stosb: [rdi] = al, rdi++, rcx--; 重复 rcx 次
    movzx eax, sil         ; al = (uint8_t)c
    mov  rcx, rdx          ; rcx = n
    ; 广播 al 到整个 rax（8字节），用于 rep stosq
    mov  ah, al            ; ah = al
    movzx eax, ax          ; eax = (uint16_t)al
    imul  eax, eax, 0x10001 ; eax = al repeated in all 4 bytes? No, use simpler:
    ; 简单版：直接用 rep stosb
    mov  al, sil
    rep  stosb             ; 逐字节填充
    mov  rax, rdi          ; 注意: rep stosb 之后 rdi 已经移动了，需要返回原始值
    sub  rax, rdx          ; rax = original dst
    ret

; ============================================================
; int my_strcmp(const char* s1, const char* s2)
; 返回: 0 相等, <0 s1<s2, >0 s1>s2
; ============================================================
.global my_strcmp
my_strcmp:
    ; rdi=s1, rsi=s2
.strcmp_loop:
    movzx eax, byte ptr [rdi]   ; eax = *s1 (零扩展)
    movzx ecx, byte ptr [rsi]   ; ecx = *s2
    test  al, al                ; 检查 *s1 是否为 '\0'
    jz    .strcmp_end           ; 如果 s1 结束，退出
    cmp   al, cl                ; 比较 *s1 和 *s2
    jne   .strcmp_end           ; 不相等，退出
    inc   rdi                   ; s1++
    inc   rsi                   ; s2++
    jmp   .strcmp_loop
.strcmp_end:
    sub   eax, ecx              ; 返回差值：*s1 - *s2
    ret
