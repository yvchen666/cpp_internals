# Phase 05 — Mini JIT Engine

## 概述

本 Phase 整合前四个 Phase 的所有组件，构建一个完整的端到端 JIT 编译引擎：从字符串输入，经过解析（Parser）、AST 构建、代码生成（Encoder），到 mmap 可执行内存，最终以函数指针形式调用 JIT 编译后的代码。这是一个精简但功能完整的 JIT 编译器原型。

---

## 1. 完整架构

```mermaid
flowchart TD
    A["输入: 'a * 2 + b'"] --> B["Parser (phase03)<br/>递归下降解析"]
    B --> C["AST\n BinOp(+, BinOp(*, a, 2), b)"]
    C --> D["MiniJit::codegen()<br/>递归代码生成"]
    D --> E["Encoder (phase02)<br/>生成 x86-64 字节序列"]
    E --> F["mmap (phase01)<br/>可执行内存"]
    F --> G["fn_t = (fn_t)mem<br/>函数指针"]
    G --> H["fn(5, 3) = 13<br/>直接调用！"]

    style A fill:#3498db,color:#fff
    style C fill:#e67e22,color:#fff
    style F fill:#2ecc71,color:#fff
    style H fill:#e74c3c,color:#fff
```

---

## 2. MiniJit 引擎设计

### 2.1 核心接口

```cpp
class MiniJit {
public:
    typedef long (*fn_t)(long, long);  // JIT 函数类型: fn(a, b) -> long

    // 编译表达式字符串为可调用函数
    fn_t compile(const std::string& src) {
        Parser parser(src);
        auto ast = parser.parse_expr();   // 1. 解析为 AST

        Encoder enc;
        codegen(ast.get(), enc);          // 2. AST → 机器码字节
        enc.ret();                        // 3. 添加 ret 指令

        void* mem = mmap(nullptr, 4096,   // 4. 分配可写内存
            PROT_READ|PROT_WRITE,
            MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
        memcpy(mem, enc.data(), enc.size()); // 5. 复制机器码
        mprotect(mem, 4096, PROT_READ|PROT_EXEC); // 6. 改为可执行
        return (fn_t)mem;                 // 7. 返回函数指针
    }
};
```

### 2.2 代码生成器

```cpp
void codegen(const Expr* expr, Encoder& enc) {
    if (auto* num = dynamic_cast<const NumberExpr*>(expr)) {
        // 常量：mov rax, num->value
        enc.mov_r64_imm64(RAX, num->value);

    } else if (auto* var = dynamic_cast<const VarExpr*>(expr)) {
        // 变量：从参数寄存器读取
        if (var->name == "a")      enc.mov_r64_r64(RAX, RDI);  // a→rdi
        else if (var->name == "b") enc.mov_r64_r64(RAX, RSI);  // b→rsi
        else                       enc.mov_r64_imm64(RAX, 0);

    } else if (auto* bin = dynamic_cast<const BinOpExpr*>(expr)) {
        // 二元操作：先算 rhs，压栈，再算 lhs，pop，操作
        codegen(bin->rhs.get(), enc);  // rax = rhs
        enc.push_r64(RAX);             // 保存 rhs
        codegen(bin->lhs.get(), enc);  // rax = lhs
        enc.pop_r64(RCX);              // rcx = rhs
        // rax = lhs op rcx(rhs)
        switch(bin->op) {
            case '+': enc.add_r64_r64(RAX, RCX); break;
            case '*': enc.imul_r64_r64(RAX, RCX); break;
            case '-': enc.emit(0x48); enc.emit(0x29); enc.emit(0xC8); break;
            case '/': enc.emit(0x48); enc.emit(0x99);        // cqo
                      enc.emit(0x48); enc.emit(0xF7); enc.emit(0xF9); // idiv rcx
                      break;
        }
    }
}
```

---

## 3. 代码生成的栈策略

### 3.1 为什么用栈保存中间值

Phase 04 展示了寄存器分配的复杂性。Mini JIT 采用最简单的策略：用**运行时栈**保存所有中间值。

```
优点：
  - 实现简单，无需寄存器分配算法
  - 正确性容易验证
  - 对嵌套深度无限制（只受栈大小限制）

缺点：
  - 每个子表达式都需要 push/pop（内存访问）
  - 性能比经过寄存器分配的代码差
  - 实际 JIT 编译器会用寄存器分配来消除大多数 push/pop
```

### 3.2 栈使用示例：`(a + b) * (a - b)`

```
AST:
  BinOp('*',
    BinOp('+', a, b),
    BinOp('-', a, b))

codegen(* 节点):
  先算 rhs = BinOp('-', a, b):
    先算 rhs = b:
      mov rax, rsi          ; rax = b
    push rax                ; 栈: [b]
    先算 lhs = a:
      mov rax, rdi          ; rax = a
    pop rcx                 ; rcx = b, 栈: []
    sub rax, rcx            ; rax = a - b
  push rax                  ; 栈: [a-b]
  再算 lhs = BinOp('+', a, b):
    先算 rhs = b:
      mov rax, rsi          ; rax = b
    push rax                ; 栈: [a-b, b]
    先算 lhs = a:
      mov rax, rdi          ; rax = a
    pop rcx                 ; rcx = b, 栈: [a-b]
    add rax, rcx            ; rax = a + b
  pop rcx                   ; rcx = a-b, 栈: []
  imul rax, rcx             ; rax = (a+b)*(a-b) ✓

fn(5, 3) = (5+3)*(5-3) = 8*2 = 16 ✓
```

---

## 4. 各测试用例的生成代码

### 4.1 常量 `"42"`

```asm
mov rax, 42     ; 48 B8 2A 00 00 00 00 00 00 00
ret             ; C3
```

### 4.2 变量 `"a"`

```asm
mov rax, rdi    ; 48 89 F8
ret             ; C3
```

### 4.3 加法 `"a + b"`

```asm
mov rax, rsi    ; 48 89 F0  (rhs = b)
push rax        ; 50
mov rax, rdi    ; 48 89 F8  (lhs = a)
pop rcx         ; 59
add rax, rcx    ; 48 01 C8
ret             ; C3
```

### 4.4 复杂 `"a * 2 + b"`

```asm
; 外层 + 的 rhs = b
mov rax, rsi    ; rax = b
push rax        ; 栈: [b]

; 外层 + 的 lhs = a*2
;   内层 * 的 rhs = 2
    mov rax, 2  ; rax = 2
    push rax    ; 栈: [b, 2]
;   内层 * 的 lhs = a
    mov rax, rdi; rax = a
    pop rcx     ; rcx = 2, 栈: [b]
    imul rax,rcx; rax = a*2

pop rcx         ; rcx = b, 栈: []
add rax, rcx    ; rax = a*2 + b
ret
```

---

## 5. 正确性验证

每个测试同时用解释器（AST eval）和 JIT 函数验证结果一致：

```cpp
TEST(MiniJit, Complex) {
    MiniJit jit;
    auto fn = jit.compile("a * 2 + b");

    EXPECT_EQ(fn(5, 3), 13);  // 5*2 + 3 = 13
    EXPECT_EQ(fn(0, 7), 7);   // 0*2 + 7 = 7

    // 同时用解释器验证
    Parser p("a * 2 + b");
    auto ast = p.parse_expr();
    EXPECT_EQ(ast->eval({{"a",5},{"b",3}}), 13);  // 必须一致
}
```

### 5.1 验证策略

```
级别 1（快速验证）：特定测试输入的期望输出
级别 2（随机测试）：对随机输入，JIT 结果 == 解释器结果
级别 3（代码审查）：用 objdump 反汇编 JIT 代码，手工验证
级别 4（边界情况）：整数溢出、除以零、变量未定义
```

---

## 6. 与工业级 JIT 的差距

### 6.1 V8 JavaScript 引擎的 JIT 架构

```
V8 三层 JIT:
  Ignition     → 字节码解释器（快速启动，低优化）
  Sparkplug    → 非优化 JIT（直接将字节码编译为机器码）
  Maglev       → 中等优化 JIT（基本数据流分析）
  Turbofan     → 高优化 JIT（内联、逃逸分析、SIMD 向量化等）

Mini JIT（本 Phase）相当于：Sparkplug 的超简化版本
```

### 6.2 LLVM JIT 架构

```
LLVM JIT (OrcJIT / MCJIT):
  前端（Clang）→ LLVM IR（中间表示）
  LLVM 优化 pass（100+ 优化策略）
  LLVM 后端（指令选择、寄存器分配、指令调度）
  → 机器码

优势：复用 LLVM 的全部优化（接近 AOT 编译质量）
劣势：JIT 延迟较高（复杂优化需要时间）
```

### 6.3 本 Mini JIT 的局限

| 功能 | Mini JIT | 工业级 JIT |
|------|---------|-----------|
| 表达式类型 | 简单算术 | 任意语言特性 |
| 寄存器分配 | 无（全部溢出到栈） | 线性扫描/图着色 |
| 优化 | 无 | 常量折叠、内联、循环优化 |
| 类型系统 | 仅 int64 | 动态类型、多态 |
| 内存管理 | 手动 munmap | GC/引用计数 |
| 热度检测 | 无 | 仅编译热点函数 |
| 去优化 | 无 | 支持（当假设失效时） |

---

## 7. 性能分析

### 7.1 编译阶段开销

```
compile("a * 2 + b") 的各阶段耗时（估计）：

解析（Parser）:     ~1 µs
代码生成（codegen）: ~1 µs
mmap:               ~5 µs
memcpy:             <1 µs
mprotect:           ~5 µs
总计:               ~12 µs
```

### 7.2 执行阶段对比

```
fn(5, 3) 一次调用耗时:
  JIT 版本：    ~2 ns（纯寄存器运算 + 几次 push/pop）
  解释器版本：  ~300 ns（virtual 调用 + 递归 + map 查找）
  手写 C 版本： ~1 ns（优化编译器消除了所有 push/pop）

盈亏平衡点：
  JIT 编译成本 12 µs / (300-2 ns/次) ≈ 40 次调用后 JIT 开始盈利
```

---

## 8. 扩展方向

### 8.1 支持更多运算符

```cpp
// 可以扩展 codegen 支持：
// 取模 (%)：idiv 之后 rdx 是余数
// 位运算 (&, |, ^)：and/or/xor 指令
// 比较运算 (<, >, ==)：cmp + setcc 指令
// 三元运算 (?:)：cmp + cmov（条件移动）
```

### 8.2 支持更多变量

```cpp
// 目前只支持 a(rdi), b(rsi)
// 扩展：c→rdx, d→rcx, e→r8, f→r9（6个参数寄存器）
// 更多变量：通过栈传递（需要生成函数 prolog/epilog）
```

### 8.3 集成寄存器分配

```cpp
// 第一遍：收集所有 vreg 的活跃区间
// 调用 LinearScanAllocator（Phase 04）
// 第二遍：代码生成时用实际物理寄存器替代 push/pop
// 效果：消除大部分栈访问，性能接近手写汇编
```

### 8.4 添加函数调用支持

```cpp
// 生成调用外部 C 函数的代码
// 需要保存调用者保存寄存器（rax, rcx, rdx, rsi, rdi, r8-r11）
// 对齐栈到 16 字节
// 通过 rax 调用函数地址
```

---

## 9. 调试技巧

### 9.1 打印生成的机器码

```cpp
fn_t fn = jit.compile("a * 2 + b");
// 打印字节
printf("Generated %zu bytes:\n", enc.size());
for (size_t i = 0; i < enc.size(); i++)
    printf("%02X ", enc.data()[i]);
// 写入文件后用 objdump 反汇编
```

### 9.2 用 GDB 单步执行 JIT 代码

```bash
gdb ./test_mini_jit
(gdb) break MiniJit::compile
(gdb) run --gtest_filter="MiniJit.Complex"
(gdb) si  # 步入 JIT 函数
(gdb) disas  # 反汇编当前帧
```

---

## 10. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 先算 rhs 再算 lhs | 保证 rhs 在栈上，lhs 计算不影响它 |
| rax 作为唯一累加器 | 所有节点的结果都放入 rax |
| push/pop 保存中间值 | 简单正确，但有内存访问开销 |
| ret 在最后才加 | codegen 不生成 ret，compile() 在最后加 |
| mprotect 在 memcpy 之后 | 先写入代码，再改为可执行 |
| 除法前必须 cqo | 将 rax 符号扩展到 rdx:rax |
| 函数签名 fn(long, long)->long | a→rdi, b→rsi, 返回→rax |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase05_mini_jit/test_mini_jit
# 预期:
# [==========] Running 6 tests from 1 test suite.
# [  PASSED  ] 6 tests (Constant, Variable, Addition, Multiply, Complex, Nested)
```
