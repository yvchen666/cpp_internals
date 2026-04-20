# Phase 02 — 调用约定 / 栈帧 / ABI

## 一、System V AMD64 ABI 完整说明

### 参数传递顺序

```
整数/指针参数（按顺序）:
  第1个 → RDI
  第2个 → RSI
  第3个 → RDX
  第4个 → RCX
  第5个 → R8
  第6个 → R9
  第7个+ → 从右向左压栈（调用方在call前压入）

浮点参数:  XMM0 → XMM7
返回值:    整数/指针 → RAX; 大结构体 → RDI 传隐式指针
```

### Caller-saved vs Callee-saved

| 类别 | 寄存器 | 含义 |
|------|--------|------|
| Caller-saved（调用者保存）| RAX,RCX,RDX,RSI,RDI,R8,R9,R10,R11 | 函数调用后可能被覆盖，调用前如需保留必须自己保存 |
| Callee-saved（被调者保存）| RBX,RBP,R12,R13,R14,R15 | 函数如使用这些寄存器，必须先 push 后 pop 还原 |

---

## 二、栈帧完整布局

```mermaid
graph TD
    subgraph "调用 sum8(1,2,3,4,5,6,7,8) 时的栈"
        direction TB
        HIGH["高地址"]
        H["[rbp+24] = h = 8  (第8个参数，最后压栈)"]
        G["[rbp+16] = g = 7  (第7个参数)"]
        RET["[rbp+8]  = return address  (call 指令压入)"]
        OLDBP["[rbp+0]  = saved rbp  (函数序言 push rbp)"]
        LOCAL1["[rbp-8]  = 局部变量 a"]
        LOCAL2["[rbp-16] = 局部变量 b"]
        RSP["← RSP (当前栈顶)"]
        LOW["低地址"]
        RED["红区 [rsp-128] ~ [rsp-1]\n叶函数可免费使用，无需修改rsp"]

        HIGH --> H --> G --> RET --> OLDBP --> LOCAL1 --> LOCAL2 --> RSP --> RED --> LOW
    end
```

---

## 三、函数序言与尾声

```asm
; 标准序言（有局部变量）：
my_function:
    push rbp           ; 1. 保存调用方帧指针到栈
    mov  rbp, rsp      ; 2. 建立本函数帧基址
    sub  rsp, 32       ; 3. 分配局部变量空间（必须16字节对齐！）

; 函数体 ...

; 标准尾声：
    mov  rsp, rbp      ; 4. 恢复栈指针（释放局部变量）
    pop  rbp           ; 5. 恢复调用方帧指针
    ret                ; 6. 弹出 return address 并跳转

; 等价于：
    leave              ; = mov rsp,rbp + pop rbp (一条指令)
    ret
```

---

## 四、关于栈的16字节对齐要求

System V ABI 要求：在 `call` 指令执行**前**，RSP 必须是 16 字节对齐的。
`call` 会把 return address（8字节）压栈，使 RSP -= 8，所以进入函数时 RSP 通常是 **16n+8** 对齐的。

```asm
my_function:
    push rbp         ; rsp -= 8，现在 rsp 是 16 对齐的
    mov  rbp, rsp
    sub  rsp, 24     ; 局部变量：24 bytes → rsp 仍然16对齐 ✓
    ; 如果 sub rsp, 8，则 rsp 只有8对齐 ✗（会导致 SSE 指令崩溃）
```

---

## 五、运行实验

```bash
./phase02_test
# 查看汇编验证栈帧
objdump -d -M intel phase02_test | grep -A 20 "sum8"
```
