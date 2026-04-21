# Module 07 — JIT 编译器

## 模块简介

本模块从零构建一个完整的 JIT（Just-In-Time）编译器。从可执行内存的申请开始，逐步覆盖 x86-64 指令编码、表达式 AST 解析、代码生成、寄存器分配，最终整合为一个端到端的 Mini JIT 引擎——输入表达式字符串，输出可立即调用的本地机器码函数。

---

## 模块架构

```mermaid
graph LR
    A["Phase 01\nmmap 可执行内存\nJIT 基础设施"] --> B["Phase 02\nx86-64 指令编码\nEncoder 类"]
    B --> C["Phase 03\n表达式 JIT\nAST + Parser + codegen"]
    C --> D["Phase 04\n寄存器分配\nLinear Scan"]
    A --> C
    B --> C
    C --> E["Phase 05\nMini JIT Engine\n端到端整合"]
    B --> E
    D -.未来可集成.-> E

    style A fill:#3498db,color:#fff
    style B fill:#9b59b6,color:#fff
    style C fill:#e67e22,color:#fff
    style D fill:#e74c3c,color:#fff
    style E fill:#2ecc71,color:#fff
```

---

## 各 Phase 概览

| Phase | 主题 | 核心技术 | 关键文件 |
|-------|------|---------|---------|
| 01 | mmap 可执行内存 | mmap/mprotect, W^X, 函数指针 | `jit_hello.cpp` |
| 02 | x86-64 指令编码 | REX, ModRM, 指令格式, 回填 | `encoder.hpp` |
| 03 | 表达式 JIT | AST, 递归下降, push/pop 策略 | `ast.hpp`, `parser.hpp`, `jit.cpp` |
| 04 | 寄存器分配 | 活跃区间, 线性扫描, 溢出 | `linear_scan.hpp` |
| 05 | Mini JIT 引擎 | 端到端整合, 完整编译流水线 | `test.cpp` |

---

## Phase 01 — mmap 可执行内存

**核心思想**：申请可写内存，写入机器码，改为可执行，通过函数指针调用。

```
W^X 原则: 不能同时 PROT_WRITE 和 PROT_EXEC

流程: mmap(RW) → emit 机器码 → mprotect(RX) → 调用

最简示例（返回 42）:
  0xB8, 0x2A, 0x00, 0x00, 0x00  // mov eax, 42
  0xC3                           // ret
  → 转为 int(*)() 并调用，返回 42
```

关键要点：
- `MAP_FAILED` 是 `(void*)-1`，不是 `NULL`
- x86-64 硬件保证写入代码后 icache 一致性，ARM 需要显式刷新
- 函数指针类型必须与生成的函数签名完全匹配

---

## Phase 02 — x86-64 指令编码

**核心思想**：理解 x86-64 的指令编码格式（REX + Opcode + ModRM），手动编码常用指令。

```
指令格式: [Legacy Prefix] [REX] Opcode [ModRM] [SIB] [Disp] [Imm]

REX: 0100WRXB
  W=1: 64位操作数
  R: 扩展 ModRM.reg（访问 R8-R15）
  B: 扩展 ModRM.rm（访问 R8-R15）

ModRM: mod(2) reg(3) rm(3)
  mod=11: 寄存器-寄存器操作

示例: mov rax, rdi  → 48 89 F8
         REX.W=48  MOV=89  ModRM(11,111,000)=F8
```

关键要点：
- 寄存器编号仅取低 3 位，第 4 位通过 REX.R/B 扩展
- 回填（Backpatching）：先 emit 占位符，之后填入正确跳转偏移
- 小端序：立即数最低字节先写

---

## Phase 03 — 表达式 JIT

**核心思想**：完整的编译流水线：字符串 → AST → 机器码。

```
文法（隐含优先级）:
  expr = term (('+' | '-') term)*
  term = factor (('*' | '/') factor)*

代码生成策略（push/pop）:
  每个节点结果放入 rax
  BinOp: 先算 rhs 压栈，再算 lhs，pop rcx，执行运算

AST 节点类型:
  NumberExpr(42)      → mov rax, 42
  VarExpr("a")        → mov rax, rdi
  BinOpExpr('+', L, R) → [rhs→rax, push, lhs→rax, pop rcx, add rax,rcx]
```

关键要点：
- 递归下降解析器通过文法层次自动处理运算符优先级
- 先算 rhs 后算 lhs，保证 rhs 在计算 lhs 时安全存放于栈
- 除法前必须 `cqo`（符号扩展 rax → rdx:rax）

---

## Phase 04 — 寄存器分配（线性扫描）

**核心思想**：Poletto & Sarkar 1999 算法，O(n log n) 时间将虚拟寄存器映射到物理寄存器。

```
输入: 每个虚拟寄存器的活跃区间 [start, end]
      （start = 第一次定义, end = 最后一次使用）

算法步骤:
  1. 按 start 排序所有区间
  2. 对每个区间，先过期（释放）已结束的活跃区间
  3. 有空闲物理寄存器 → 分配
  4. 没有空闲寄存器 → 溢出（spill）活跃时间最长的区间

溢出策略: 选择 end 最大的区间溢出，腾出寄存器给当前区间
```

关键要点：
- 活跃区间重叠 = 必须用不同物理寄存器
- 活跃集合需按 end 排序，方便过期和找最大 end
- 图着色分配质量更好但速度更慢（NP 完全），JIT 优先用线性扫描

---

## Phase 05 — Mini JIT Engine

**核心思想**：整合所有组件，提供 `compile(src)` → 可调用函数指针的完整接口。

```
MiniJit::compile("a * 2 + b"):
  1. Parser::parse_expr()    → AST
  2. codegen(ast, encoder)   → 字节序列
  3. enc.ret()               → 函数结尾
  4. mmap + memcpy           → 拷贝到可执行内存
  5. mprotect(EXEC)          → 改为可执行
  6. 返回 fn_t               → 可直接调用

fn(5, 3) = 5*2 + 3 = 13  ← 与解释器结果一致
```

关键要点：
- 生成的代码性能 ≈ 手写 C（相同的 x86 指令序列）
- 与解释器对比：JIT 约 2ns/次，解释器约 300ns/次（150倍差距）
- 约调用 40 次后，JIT 编译开销（~12µs）开始盈利

---

## 知识依赖图

```
Linux mmap/mprotect（OS 接口）
    │
    ▼
可执行内存分配（Phase 01）
    │
    ▼
x86-64 指令编码（Phase 02）
    │
    ├──▶ REX 前缀、ModRM 字节
    └──▶ 回填（Backpatching）技术
         │
         ▼
    AST + 解析器（Phase 03）
         │
         ├──▶ 递归下降解析
         └──▶ push/pop 代码生成策略
              │
              ├──▶ 寄存器分配（Phase 04）
              │    └──▶ 活跃区间、线性扫描、溢出
              │
              └──▶ Mini JIT 引擎（Phase 05）
                   └──▶ 端到端编译流水线
```

---

## JIT 编译器的工业应用

| JIT 系统 | 语言/用途 | 关键技术 |
|---------|----------|---------|
| V8 (Google) | JavaScript | Turbofan 海洋节点图, 去优化 |
| HotSpot (Oracle) | Java | C1/C2 二级 JIT, OSR |
| LuaJIT | Lua | Trace JIT, 高效的 x86 编码 |
| PyPy | Python | Tracing + Meta-JIT |
| .NET CLR (Microsoft) | C#/VB | IL → 本地代码 |
| LLVM MCJIT / OrcJIT | 通用 | 复用编译器基础设施 |
| Mesa (radeon/nouveau) | GLSL Shader | GPU 代码在 CPU 上 JIT |

---

## 构建与运行

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module07_jit

# 构建所有 Phase
cmake -B build && cmake --build build -j$(nproc)

# 运行各 Phase 测试
./build/phase01_mmap_exec/test_jit_hello
./build/phase02_x86_encoding/test_encoder
./build/phase03_expr_jit/test_expr_jit
./build/phase04_reg_alloc/test_reg_alloc
./build/phase05_mini_jit/test_mini_jit
```

---

## 深入阅读

- [Eli Bendersky: JIT compiler](https://eli.thebinaryban.com/posts/building-a-simple-jit-compiler/) — 构建简单 JIT
- [Intel 64 and IA-32 Manual Vol.2](https://software.intel.com/content/www/us/en/develop/articles/intel-sdm.html) — x86 指令编码规范
- [Poletto & Sarkar 1999: Linear Scan Register Allocation](https://dl.acm.org/doi/10.1145/330249.330250) — 线性扫描原论文
- [V8 Blog: Turbofan](https://v8.dev/blog/turbofan-jit) — V8 JIT 设计
- [LuaJIT trace JIT](http://wiki.luajit.org/Design) — Trace JIT 设计
- [LLVM OrcJIT Tutorial](https://llvm.org/docs/tutorial/BuildingAJIT1.html) — 用 LLVM 构建 JIT
