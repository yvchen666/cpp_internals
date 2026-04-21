# Phase 03 — 表达式 JIT：AST + 解析器 + 代码生成

## 概述

本 Phase 构建一个完整的"表达式 JIT 编译器"：从字符串解析（递归下降解析器）到 AST 构建（抽象语法树），再到将 AST 编译为 x86-64 机器码并立即执行。同时提供解释执行路径，方便对比 JIT 与解释执行的性能和行为。

---

## 1. 整体架构

```mermaid
flowchart LR
    A["字符串: 'a*2 + b'"] --> B[Parser<br/>递归下降解析]
    B --> C["AST:\n BinOp(+,\n  BinOp(*,Var(a),Num(2)),\n  Var(b))"]
    C --> D1[解释执行路径<br/>AST.eval(vars)]
    C --> D2[JIT 编译路径<br/>codegen → x86 机器码]
    D1 --> E1[解释结果]
    D2 --> F[mmap 可执行内存]
    F --> G["fn(a, b) 调用"]
    G --> E2[JIT 结果]
    E1 -.验证一致性.-> E2
```

---

## 2. AST 设计

### 2.1 节点层次结构

```cpp
struct Expr {                    // 基类（纯虚接口）
    virtual int eval(vars) = 0;  // 解释执行
    virtual string to_string() = 0;
};

struct NumberExpr : Expr {       // 整数常量节点
    int value;
    // eval: 直接返回 value
};

struct VarExpr : Expr {          // 变量引用节点
    string name;
    // eval: 在 vars 表中查找 name
};

struct BinOpExpr : Expr {        // 二元运算节点
    char op;                     // '+', '-', '*', '/'
    unique_ptr<Expr> lhs, rhs;
    // eval: 递归求值 lhs 和 rhs，然后执行 op
};
```

### 2.2 AST 示例

表达式 `"a * 2 + b"` 的 AST：

```
BinOpExpr('+')
├── BinOpExpr('*')
│   ├── VarExpr("a")
│   └── NumberExpr(2)
└── VarExpr("b")
```

`to_string()` 输出：`"((a*2)+b)"`（完全括号化，消除歧义）

### 2.3 解释执行

```cpp
int eval(const map<string,int>& vars) {
    int l = lhs->eval(vars), r = rhs->eval(vars);
    switch(op) {
        case '+': return l + r;
        case '-': return l - r;
        case '*': return l * r;
        case '/': return r ? l / r : 0;  // 防止除以零
    }
}
```

---

## 3. 递归下降解析器

### 3.1 文法定义

```
expr   → term (('+' | '-') term)*       ← 加法/减法，左结合
term   → factor (('*' | '/') factor)*  ← 乘法/除法，左结合
factor → number | variable | '(' expr ')'
```

这套文法自动处理运算符优先级：`*`/`/` 优先级高于 `+`/`-`，因为乘法在更深层（term）解析。

### 3.2 解析器实现

```cpp
class Parser {
    const string& src_;
    size_t pos_ = 0;

    // expr = term (('+' | '-') term)*
    unique_ptr<Expr> parse_expr() {
        auto lhs = parse_term();
        while (peek() == '+' || peek() == '-') {
            char op = consume();
            auto rhs = parse_term();
            lhs = make_unique<BinOpExpr>(op, move(lhs), move(rhs));
        }
        return lhs;  // 左结合：连续构建嵌套 BinOpExpr
    }

    // term = factor (('*' | '/') factor)*
    unique_ptr<Expr> parse_term() {
        auto lhs = parse_factor();
        while (peek() == '*' || peek() == '/') {
            char op = consume();
            auto rhs = parse_factor();
            lhs = make_unique<BinOpExpr>(op, move(lhs), move(rhs));
        }
        return lhs;
    }

    // factor = number | variable | '(' expr ')'
    unique_ptr<Expr> parse_factor() {
        if (peek() == '(') {
            consume();  // 消耗 '('
            auto e = parse_expr();
            consume();  // 消耗 ')'
            return e;
        }
        if (isdigit(peek()) || peek() == '-') { /* 解析数字 */ }
        if (isalpha(peek())) { /* 解析变量名 */ }
        throw runtime_error("Unexpected character");
    }
};
```

### 3.3 运算符优先级如何由文法决定

```
解析 "2 + 3 * 4"：

parse_expr():
  lhs = parse_term()        → 解析 "2"
    parse_factor() → NumberExpr(2)
    peek() = '+'，不是 '*'/'/'，直接返回
  peek() = '+'，继续循环
  op = '+'，rhs = parse_term()  → 解析 "3 * 4"
    parse_factor() → NumberExpr(3)
    peek() = '*'，继续循环
    op = '*'，rhs = parse_factor() → NumberExpr(4)
    返回 BinOpExpr('*', 3, 4)
  返回 BinOpExpr('+', 2, BinOpExpr('*', 3, 4))

结果 AST: (+, 2, (*, 3, 4))  ← 乘法在更深层，优先计算 ✓
```

---

## 4. JIT 代码生成策略

### 4.1 基本策略：用 rax 作累加器

```
每个 AST 节点生成的代码：将结果放入 rax

NumberExpr(42):    mov rax, 42
VarExpr("a"):      mov rax, rdi   (a 在第1参数位)
VarExpr("b"):      mov rax, rsi   (b 在第2参数位)
BinOpExpr(+, L, R):
    1. 计算 R，结果在 rax
    2. push rax          (保存 R 的结果到栈)
    3. 计算 L，结果在 rax
    4. pop rcx           (恢复 R 的结果到 rcx)
    5. add rax, rcx      (rax = L + R)
```

### 4.2 BinOpExpr 代码生成详解

```cpp
void codegen(const Expr* expr, Encoder& enc) {
    if (auto* bin = dynamic_cast<const BinOpExpr*>(expr)) {
        // 关键顺序：先求 rhs，再求 lhs！
        codegen(bin->rhs.get(), enc);  // rax = rhs
        enc.push_r64(RAX);             // 保存 rhs 到栈
        codegen(bin->lhs.get(), enc);  // rax = lhs（不影响栈）
        enc.pop_r64(RCX);              // rcx = rhs（从栈恢复）
        // 此时: rax = lhs, rcx = rhs
        switch(bin->op) {
            case '+': enc.add_r64_r64(RAX, RCX);   break;
            case '*': enc.imul_r64_r64(RAX, RCX);  break;
            case '-': enc.emit(0x48); enc.emit(0x29); enc.emit(0xC8); break;
                      // sub rax, rcx: 48 29 C8
            case '/': enc.emit(0x48); enc.emit(0x99);        // cqo
                      enc.emit(0x48); enc.emit(0xF7); enc.emit(0xF9); // idiv rcx
                      break;
        }
    }
}
```

### 4.3 为什么先求 rhs 后求 lhs

考虑表达式 `a + b`，调用 `codegen(BinOpExpr('+', a, b))`：

```
正确顺序（先 rhs 后 lhs）:
  1. codegen(b)     → mov rax, rsi  (rax=b)
  2. push rax       → [rsi 值] 压栈
  3. codegen(a)     → mov rax, rdi  (rax=a)
  4. pop rcx        → rcx = b（从栈恢复）
  5. add rax, rcx   → rax = a + b  ✓

如果先 lhs 后 rhs（错误）:
  1. codegen(a)     → mov rax, rdi  (rax=a)
  2. push rax       → [rdi 值] 压栈
  3. codegen(b)     → mov rax, rsi  (rax=b)  ← 覆盖了 rax!
  4. pop rcx        → rcx = a
  5. add rax, rcx   → rax = b + a  结果虽然相同，
                          但对减法/除法顺序就错了!
```

---

## 5. 生成代码示例：`a * 2 + b`

AST：`BinOpExpr('+', BinOpExpr('*', VarExpr(a), NumberExpr(2)), VarExpr(b))`

```
codegen(BinOpExpr('+', ...)):
  先求 rhs = VarExpr(b):
    mov rax, rsi      ; 48 89 F0
  push rax:
    push rax          ; 50
  再求 lhs = BinOpExpr('*', VarExpr(a), NumberExpr(2)):
    先求 rhs = NumberExpr(2):
      mov rax, 2      ; 48 B8 02 00 00 00 00 00 00 00
    push rax          ; 50
    再求 lhs = VarExpr(a):
      mov rax, rdi    ; 48 89 F8
    pop rcx           ; 59
    imul rax, rcx     ; 48 0F AF C1
  pop rcx             ; 59（恢复 b）
  add rax, rcx        ; 48 01 C8

fn(5, 3):
  rdi=5, rsi=3
  mov rax, 3          ; rax=3（rhs=b）
  push rax            ; 栈:[3]
  mov rax, 2          ; rax=2（rhs=2）
  push rax            ; 栈:[3,2]
  mov rax, 5          ; rax=5（lhs=a）（rdi=5）
  pop rcx             ; rcx=2, 栈:[3]
  imul rax, rcx       ; rax=10（a*2=5*2）
  pop rcx             ; rcx=3, 栈:[]
  add rax, rcx        ; rax=13（10+3）✓
```

---

## 6. 解释执行 vs JIT 编译性能对比

### 6.1 解释执行的开销

```
解释执行 AST.eval()：
  每个节点：virtual 函数调用（间接跳转）
           dynamic_cast 或 type 检查
           递归调用（函数栈帧创建/销毁）
           map 查找（VarExpr）

对于复杂表达式，每次求值的开销：~ 几百到几千 ns
```

### 6.2 JIT 编译的开销

```
JIT 编译一次（编译时间）：
  解析 + 代码生成 + mprotect：~ 几十 µs

JIT 执行（运行时间）：
  直接 x86 指令执行：~ 几 ns

适合场景：表达式被调用 >> 100 次时，JIT 编译的均摊成本才划算
```

### 6.3 性能对比实验

```cpp
auto expr = parser.parse();
auto jit_fn = jit.compile("a * 2 + b");

// 解释执行
auto t1 = clock();
for (int i = 0; i < 1000000; i++) expr->eval({{"a",i},{"b",i}});
auto t2 = clock();
// 解释器：~ 300-500 ns/次

// JIT 执行
for (int i = 0; i < 1000000; i++) jit_fn(i, i);
auto t3 = clock();
// JIT：~ 2-5 ns/次（与手写 C 代码相同速度）
```

---

## 7. 除法的特殊处理

x86-64 的 `idiv` 指令要求被除数在 `rdx:rax`（128 位），先用 `cqo` 做符号扩展：

```asm
; 计算 rax / rcx，结果在 rax，余数在 rdx
cqo          ; 48 99  将 rax 符号扩展到 rdx:rax（Sign-extend rAX into rDX:rAX）
idiv rcx     ; 48 F7 F9  rdx:rax ÷ rcx，商→rax，余数→rdx
```

在代码生成中：
```cpp
case '/':
    // cqo: 48 99
    enc.emit(0x48); enc.emit(0x99);
    // idiv rcx: 48 F7 F9
    enc.emit(0x48); enc.emit(0xF7); enc.emit(0xF9);
    break;
```

**注意**：执行 `idiv` 前 `rdx` 必须是 `rax` 的符号扩展，否则结果错误。`cqo` 正好做这件事。

---

## 8. 变量绑定约定

本实现约定变量 `a` 和 `b` 分别通过第 1、2 个参数传入（`rdi`、`rsi`）：

```cpp
} else if (auto* var = dynamic_cast<const VarExpr*>(expr)) {
    if (var->name == "a")      enc.mov_r64_r64(RAX, RDI);  // a → rdi
    else if (var->name == "b") enc.mov_r64_r64(RAX, RSI);  // b → rsi
    else                       enc.mov_r64_imm64(RAX, 0);  // 未知变量 → 0
}
```

扩展支持更多变量：将变量绑定到 `rdx`（第 3 参数）、`rcx`（第 4 参数）等，或者通过栈传递（参数超过 6 个时）。

---

## 9. 关键规则汇总

| 规则 | 说明 |
|------|------|
| 每个 AST 节点结果放入 rax | 统一的"累加器"约定，简化代码生成 |
| 先求 rhs，push，再求 lhs | 保证 lhs 计算时 rhs 安全保存在栈上 |
| push/pop 保存中间值 | 栈是天然的中间值存储（无需显式寄存器分配） |
| 除法前必须 cqo | 将 rax 符号扩展到 rdx:rax |
| 变量 a→rdi, b→rsi | 函数参数寄存器约定 |
| 未知变量返回 0 | 安全的默认行为 |

---

## 构建与运行

```bash
cmake -B build && cmake --build build -j$(nproc)
./build/phase03_expr_jit/test_expr_jit
# 预期:
# [  PASSED  ] 4 tests (AstEval, Parser, JitCompile, ParseComplex)
```
