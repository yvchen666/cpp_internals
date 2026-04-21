# Phase 05 — LTO 与 PGO

## 一、跨编译单元优化的必要性

### 问题背景

C++ 程序通常由多个 `.cpp` 文件（翻译单元，TU）组成，每个 TU 独立编译：

```
a.cpp ──────→ a.o   ]
b.cpp ──────→ b.o   ]──→ 链接 ──→ 可执行文件
c.cpp ──────→ c.o   ]

传统编译：每个 .o 独立优化，编译器无法跨文件看到：
  - a.cpp 中 main 调用 b.cpp 的 compute()
  - b.cpp 中 compute(42) 是常量参数
  → 编译器无法内联 compute，无法折叠 42
```

LTO（Link-Time Optimization）解决这个问题：在链接阶段，所有 TU 的 IR 一起参与优化。

---

## 二、LTO 原理

### 工作流程

```mermaid
flowchart LR
    subgraph "传统编译"
        A1["a.cpp"] -->|"编译"| AO1["a.o\n(机器码)"]
        B1["b.cpp"] -->|"编译"| BO1["b.o\n(机器码)"]
        AO1 --> LD1["链接\n(只做地址填写)"]
        BO1 --> LD1
        LD1 --> EXE1["可执行文件\n(无跨文件优化)"]
    end

    subgraph "LTO 编译"
        A2["a.cpp"] -->|"-flto 编译"| AO2["a.o\n(IR + 机器码)"]
        B2["b.cpp"] -->|"-flto 编译"| BO2["b.o\n(IR + 机器码)"]
        AO2 --> LD2["链接+优化\n(IR合并，全程序优化)"]
        BO2 --> LD2
        LD2 --> EXE2["可执行文件\n(跨文件内联/优化)"]
    end
```

### LTO 的关键能力

```
1. 跨文件内联（Cross-TU Inlining）：
   main() 调用 compute(42)，compute 定义在 b.cpp
   LTO: 将 compute 内联进 main，再折叠常量 42
   → compute(42) = 42*42 + 2*42 + 1 = 1849 + 84 + 1 = 1934
   → main 直接返回 1934，compute 调用完全消失！

2. 全程序死代码消除：
   某函数只被内部调用且已内联 → 完全删除原函数体

3. 跨文件别名分析：
   看到所有调用点，能做更精确的别名推断

4. 虚函数去虚化（Devirtualization）：
   某虚函数只有一个实现，LTO 可以去虚化为直接调用
```

---

## 三、代码示例（a.cpp + b.cpp）

```cpp
// a.cpp：调用者
int compute(int x);  // 声明，定义在 b.cpp
int main() {
    int result = compute(42);      // 调用
    printf("compute(42) = %d\n", result);
    return 0;
}

// b.cpp：被调用者
int compute(int x) {
    return x * x + 2 * x + 1;     // = (x+1)^2 = 43^2 = 1849
}
```

### 无 LTO vs 有 LTO 的汇编差别

```bash
# 无 LTO：
g++ -O2 a.cpp b.cpp -o no_lto
objdump -d -M intel no_lto | grep -A 20 "main"
# 预期：
# call _Z7computei    ← 调用 compute（无法内联）

# 有 LTO：
g++ -O2 -flto a.cpp b.cpp -o with_lto
objdump -d -M intel with_lto | grep -A 20 "main"
# 预期：
# mov esi, 1849       ← compute(42) 被完全折叠！无 call 指令
```

---

## 四、GCC 的 Fat LTO Object

GCC 的 LTO 实现使用 **fat LTO object**：`.o` 文件同时包含**机器码**和 **GIMPLE IR**：

```
a.o (fat LTO):
┌─────────────────────────────┐
│ .text: 正常机器码            │ ← 无 LTO 时链接器使用
│ .gnu.lto_.text: GIMPLE IR   │ ← LTO 时编译器合并优化
│ .gnu.lto_.decls: 声明信息   │
└─────────────────────────────┘
```

```bash
# 查看 fat LTO object 的节区
g++ -O2 -flto -c b.cpp -o b_lto.o
readelf -S b_lto.o | grep lto   # 应看到 .gnu.lto_* 节区
```

**好处**：`-flto` 编译的 `.o` 文件可以直接用于非 LTO 链接（使用机器码部分），与非 LTO 代码兼容。

---

## 五、PGO（Profile-Guided Optimization）

### 原理

编译器的优化决策（内联/循环展开/分支布局）需要估计代码的**执行频率**，但静态分析往往不准。PGO 通过实际运行的性能数据来指导优化。

```mermaid
flowchart LR
    SRC["源代码"] -->|"Step 1: 插桩编译"| INSTR["插桩可执行文件\n(-fprofile-generate)"]
    INSTR -->|"Step 2: 用真实数据运行"| PROF["*.gcda 性能数据文件"]
    PROF --> OPT
    SRC -->|"Step 3: 使用数据优化编译"| OPT["最终优化编译\n(-fprofile-use)"]
    OPT --> EXE["最优化可执行文件"]
```

### 三步工作流

```bash
# === PGO 三步法 ===

# Step 1: 插桩编译（生成带计数器的可执行文件）
g++ -O2 -fprofile-generate a.cpp b.cpp -o pgo_instr
# 说明：-fprofile-generate 在每个基本块插入计数器

# Step 2: 运行（使用代表性输入！）
./pgo_instr
# 运行后在当前目录生成 *.gcda 文件（计数数据）
ls *.gcda   # 每个 .cpp 对应一个 .gcda

# Step 3: 使用数据重新编译（优化编译）
g++ -O2 -fprofile-use a.cpp b.cpp -o pgo_optimized
```

### 插桩的开销

```
插桩版本的开销：
- 每个基本块边缘添加原子计数器
- 运行速度约慢 10-30%
- 不要用插桩版本做性能测试！
```

### PGO 能优化什么

| 优化 | 原理 |
|------|------|
| **热路径内联** | 被频繁调用的函数 → 更积极内联 |
| **分支预测布局** | 常用分支排在前面（减少跳转）|
| **冷代码移出** | 错误处理等冷代码移到函数末尾（I-cache 友好）|
| **间接调用优化** | 虚函数/函数指针有固定目标 → 去虚化 |
| **循环展开次数** | 知道实际迭代次数 → 选最优展开因子 |

---

## 六、AutoFDO（自动 FDO）

### 传统 PGO vs AutoFDO

| 特性 | 传统 PGO | AutoFDO |
|------|---------|---------|
| 插桩 | 需要插桩编译 | 不需要（用 perf 采样）|
| 运行开销 | ~15-30% | ~1-3%（perf 采样开销）|
| 数据质量 | 精确（计数器）| 近似（采样）|
| 适用场景 | 可控环境 | 生产环境采样 |
| 工具 | GCC 内置 | perf + create_llvm_prof/autofdo |

### AutoFDO 工作流

```bash
# 1. 用 perf 在生产环境采样
perf record -b -e cycles:u -o perf.data ./production_app

# 2. 将 perf 数据转换为 GCC/LLVM 能用的格式
# （需要安装 google-perftools / autofdo）
create_gcov --binary=./production_app --profile=perf.data \
            --gcov=app.gcov -gcov_version=1

# 3. 使用 profile 重新编译
g++ -O2 -fauto-profile=app.gcov a.cpp b.cpp -o optimized
```

---

## 七、LTO + PGO 的组合

最大化优化效果：先 LTO 再 PGO，或同时开启：

```bash
# LTO + PGO 三步法
# Step 1: LTO + 插桩
g++ -O2 -flto -fprofile-generate a.cpp b.cpp -o lto_pgo_instr
./lto_pgo_instr

# Step 2: LTO + PGO 优化
g++ -O2 -flto -fprofile-use a.cpp b.cpp -o lto_pgo_optimized

# 对比各版本性能（对于 compute 这样的小例子效果不明显，
# 对大型程序通常有 10-25% 的性能提升）
```

---

## 八、Bolt/Propeller：后链接优化（Post-Link Optimization）

### 什么是后链接优化

在可执行文件已经生成后，再对其进行二进制级别的优化。

**BOLT**（Binary Optimization and Layout Tool，Meta）：
```
输入：可执行文件 + perf 数据
输出：重新布局的可执行文件

优化内容：
  - 热代码聚集（减少 I-cache miss）
  - 基本块重排（减少分支）
  - 函数排序（热函数放在一起）
  - 代码去重

效果：Facebook 生产环境报告 5-15% 性能提升
```

**Propeller**（Google）：
```
与 BOLT 类似，但在链接阶段（link-time）进行，
通过 profile 数据指导链接器的符号和函数排列顺序。
```

---

## 九、实验

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module05_compiler_linker/phase05_lto_pgo

# 编译三个版本
g++ -O2 a.cpp b.cpp -o no_lto
g++ -O2 -flto a.cpp b.cpp -o with_lto

# 对比 main 函数的汇编
echo "=== No LTO ==="
objdump -d -M intel no_lto | grep -A 15 "<main>"

echo "=== With LTO ==="
objdump -d -M intel with_lto | grep -A 15 "<main>"
# 期望：With LTO 版 compute(42) 被内联并折叠为常量 1849

# 验证 fat LTO object
g++ -O2 -flto -c b.cpp -o b_lto.o
readelf -S b_lto.o | grep -E "\.gnu\.lto|\.text"

# PGO 实验（需要多次运行）
g++ -O2 -fprofile-generate a.cpp b.cpp -o pgo_instr
./pgo_instr
g++ -O2 -fprofile-use a.cpp b.cpp -o pgo_opt 2>&1 || echo "检查 .gcda 文件是否存在"
ls *.gcda
```

---

## 十、实际项目中的 LTO/PGO 建议

```
适合使用 LTO 的场景：
  ✓ 程序有大量跨文件的小函数调用
  ✓ 模板大量使用（头文件中的代码）
  ✓ 有充足的编译时间预算
  ✓ 使用 thin LTO（-flto=thin）可大幅减少内存和时间

不适合 LTO 的场景：
  ✗ 构建时间极其宝贵的开发阶段
  ✗ 大型项目（full LTO 内存占用可能超过 RAM）
  → 改用 thin LTO: g++ -O2 -flto=thin ...

适合使用 PGO 的场景：
  ✓ 长期运行的服务（数据库/Web服务器/编译器）
  ✓ 有代表性的基准测试数据
  ✓ 代码热路径稳定（不常改变）

Chrome/Clang/Firefox 等项目：都使用 ThinLTO + PGO 组合
```
