# Phase 03 — AoS vs SoA：数据布局与缓存效率

## 目录

1. [数据布局的两种范式](#一数据布局的两种范式)
2. [Cache 利用率的量化分析](#二cache-利用率的量化分析)
3. [内存带宽的计算与测量](#三内存带宽的计算与测量)
4. [SIMD 与 SoA 的天然契合](#四simd-与-soa-的天然契合)
5. [代码深度解析](#五代码深度解析)
6. [何时选择 AoS，何时选择 SoA](#六何时选择-aos何时选择-soa)
7. [混合结构 AoSoA](#七混合结构-aosoa)
8. [编译器自动向量化分析](#八编译器自动向量化分析)
9. [编译与运行实验](#九编译与运行实验)
10. [实际工程中的选择](#十实际工程中的选择)
11. [常见误区](#十一常见误区)
12. [总结](#十二总结)

---

## 一、数据布局的两种范式

### 1.1 AoS（Array of Structs，结构体数组）

每个对象是一个结构体，所有对象组成一个数组：

```
AoS 内存布局（8字段，每字段4字节，1个结构体32字节）：

粒子0                              粒子1
┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
│x0│y0│z0│vx│vy│vz│m0│c0│x1│y1│z1│vx│vy│vz│m1│c1│...
└──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──┘
└──────── 64 字节 cache line ────────┘
   粒子0全部字段         粒子1全部字段
```

### 1.2 SoA（Struct of Arrays，数组结构体）

每个字段是一个独立的数组，所有对象的同一字段连续存放：

```
SoA 内存布局：

x:  ┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
    │x0│x1│x2│x3│x4│x5│x6│x7│x8│x9│...              │
    └──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──────────────────┘
    └──────────── 64B cache line = 16 个 x ────────────┘

y:  ┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
    │y0│y1│y2│y3│y4│y5│y6│y7│y8│y9│...              │
    └──┴──┴──┴──┴──┴──┴──┴──┴──┴──┴──────────────────┘

vx: ┌──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┬──┐
    │vx0│vx1│...                                      │
    └──┴──┴──┴──┴──┴──────────────────────────────────┘
...
```

### 1.3 两种布局的直观对比

```mermaid
graph TD
    subgraph "AoS：字段交织"
        AOS["x0 y0 z0 vx0 vy0 vz0 m0 c0 | x1 y1 z1 vx1 ..."]
        AOS --> AOS_NOTE["访问所有粒子的x：步长32字节，每次miss"]
    end
    subgraph "SoA：字段分离"
        SOA_X["x:  x0 x1 x2 x3 x4 x5 x6 x7 x8 ..."]
        SOA_VX["vx: vx0 vx1 vx2 vx3 vx4 ..."]
        SOA_X --> SOA_NOTE["访问所有粒子的x：步长4字节，连续内存"]
    end
```

---

## 二、Cache 利用率的量化分析

### 2.1 AoS 的 Cache 有效载荷计算

```cpp
// AoS 粒子结构体（particles.cpp 第 17-24 行）
struct ParticleAoS {
    float x, y, z;      // 位置：12 字节（需要）
    float vx, vy, vz;   // 速度：12 字节（需要）
    float mass;          // 质量：4 字节（不需要）
    float charge;        // 电荷：4 字节（不需要）
    // 总计：32 字节
};
```

执行 `update_position`（只用 x/y/z/vx/vy/vz）时的 cache 效率：

```
一个 cache line（64 字节）装 2 个粒子：
  粒子0：x0 y0 z0 vx0 vy0 vz0 [m0] [c0]  ← m0/c0 无用
  粒子1：x1 y1 z1 vx1 vy1 vz1 [m1] [c1]  ← m1/c1 无用

有效载荷 = 24B（有用） / 32B（结构体） = 75%
即每个 cache line 中 16 字节（2×8字节）被白白加载

对 N=1,000,000 个粒子：
  实际 DRAM 传输 = N × 32B = 32 MB
  有效数据量    = N × 24B = 24 MB
  浪费带宽      = N × 8B  =  8 MB（25% 带宽浪费）
```

### 2.2 SoA 的 Cache 有效载荷计算

```cpp
// SoA 粒子结构体（particles.cpp 第 40-48 行）
struct ParticlesSoA {
    std::vector<float> x, y, z;     // 每个数组 4MB
    std::vector<float> vx, vy, vz;  // 每个数组 4MB
    std::vector<float> mass;         // 4MB（遍历时不加载）
    std::vector<float> charge;       // 4MB（遍历时不加载）
};
```

执行 `update_position` 时：

```
只访问 x[], vx[] 数组（y/z/vy/vz 类似）：
  x  数组：[x0  x1  x2  x3  x4  x5  x6  x7  x8  x9  x10 x11 x12 x13 x14 x15]
           └────────── 64B cache line，全部有用！──────────┘
  vx 数组：[vx0 vx1 vx2 vx3 vx4 vx5 vx6 vx7 vx8 vx9 ...vx15]
           └────────── 64B cache line，全部有用！──────────┘

有效载荷 = 100%！
mass[] 和 charge[] 在 update_position 中完全不被触碰
```

### 2.3 量化对比表

| 指标 | AoS | SoA |
|------|-----|-----|
| 每个粒子结构体大小 | 32 B | — |
| update_position 有效字节/粒子 | 24 B | 24 B |
| 实际加载字节/粒子 | 32 B | 24 B |
| Cache 有效载荷 | 75% | 100% |
| DRAM 传输量（1M粒子） | 32 MB | 24 MB |
| 硬件预取友好度 | 中（步长32B） | 高（步长4B，连续） |
| SIMD 向量化难度 | 高（需deinterleave） | 低（直接加载） |

---

## 三、内存带宽的计算与测量

### 3.1 理论带宽需求

```
update_position 操作：
  p.x += p.vx * dt;  →  读 x，读 vx，写 x
  p.y += p.vy * dt;  →  读 y，读 vy，写 y
  p.z += p.vz * dt;  →  读 z，读 vz，写 z

每个粒子的内存操作：
  读：x + vx + y + vy + z + vz = 6 × 4B = 24 B
  写：x + y + z = 3 × 4B = 12 B
  合计：36 B（考虑 cache line 写分配时实际更多）

N = 1,000,000 粒子：
  最小内存访问量 = 1M × 36B = 36 MB

AoS 实际访问量：
  加载每个粒子（32B），含无用的 mass/charge（8B）
  = 1M × (32B读 + 24B写) = 56 MB  ← 额外 20MB 无用传输

SoA 实际访问量：
  只加载需要的 6 个数组
  = 1M × (24B读 + 12B写) = 36 MB  ← 接近最优
```

### 3.2 用 perf 测量内存带宽

```bash
# 测量 LLC-load-misses（去 DRAM 的次数）
perf stat -e LLC-load-misses,LLC-store-misses \
          ./particles_bench

# AoS 典型结果：
# LLC-load-misses:   ~500,000   (500K × 64B = 32 MB)
# LLC-store-misses:  ~375,000   (375K × 64B = 24 MB)

# SoA 典型结果：
# LLC-load-misses:   ~375,000   (375K × 64B = 24 MB)
# LLC-store-misses:  ~188,000   (188K × 64B = 12 MB)
# 减少 ~25% DRAM 访问（与有效载荷分析吻合）
```

### 3.3 内存带宽计算公式

```
带宽利用率 = 有效数据量 / 实际传输量

AoS：24 MB / 32 MB = 75%
SoA：24 MB / 24 MB = 100%

实际性能差距通常大于 25%，原因：
1. SoA 的连续访问触发更好的硬件预取（隐藏延迟）
2. SoA 使编译器自动向量化成为可能（进一步提速 4~8x）
3. SoA 减少 cache set 竞争（字段分离到不同缓存组）
```

---

## 四、SIMD 与 SoA 的天然契合

### 4.1 SIMD 基本概念

SIMD（Single Instruction, Multiple Data）：一条指令处理多个数据。

```
标量（Scalar）：
  一条 addss 处理 1 个 float

SSE（128位）：
  一条 addps 同时处理 4 个 float

AVX2（256位）：
  一条 vaddps 同时处理 8 个 float

AVX-512（512位）：
  一条 vaddps 同时处理 16 个 float
```

### 4.2 SoA 为何对 SIMD 天然友好

```cpp
// SoA + AVX2 更新 x 坐标（一次处理 8 个粒子）
// particles.cpp 的 update_position_soa 经编译器向量化后等价于：

__m256 vx8 = _mm256_loadu_ps(&p.vx[i]);    // 一次加载 8 个 vx
__m256 x8  = _mm256_loadu_ps(&p.x[i]);     // 一次加载 8 个 x
__m256 dt8 = _mm256_set1_ps(dt);
x8 = _mm256_fmadd_ps(vx8, dt8, x8);        // 8个 x += vx * dt（并行）
_mm256_storeu_ps(&p.x[i], x8);             // 写回 8 个 x
```

### 4.3 AoS 的 SIMD 困境

```cpp
// AoS 要向量化 x 坐标更新，必须先提取所有 x：
// 内存中：[x0 y0 z0 vx0 vy0 vz0 m0 c0 | x1 y1 z1 vx1 ...]

// 方法 1：gather（低效）
__m256i idx = _mm256_set_epi32(7*8, 6*8, 5*8, 4*8, 3*8, 2*8, 1*8, 0*8);
__m256 x8 = _mm256_i32gather_ps(&aos[0].x, idx, 4);  // gather 很慢

// 方法 2：手动转置（更慢）
float xs[8] = {aos[0].x, aos[1].x, ..., aos[7].x};  // 8次单独加载
__m256 x8 = _mm256_loadu_ps(xs);
// 处理完还要写回各自位置

// 结论：AoS 的 SIMD 向量化需要额外的 gather/scatter 操作，
// 指令数多 2~4 倍，且 gather 延迟高（~20 cycles vs 加载 ~5 cycles）
```

### 4.4 编译器自动向量化的条件

```cpp
// SoA 代码（particles.cpp 第 50-55 行）：
void update_position_soa(ParticlesSoA& p, int n, float dt) {
    for (int i = 0; i < n; i++) p.x[i] += p.vx[i] * dt;
    // ↑ 编译器看到：连续内存访问 + 无依赖 → 自动向量化为 AVX2
    for (int i = 0; i < n; i++) p.y[i] += p.vy[i] * dt;
    for (int i = 0; i < n; i++) p.z[i] += p.vz[i] * dt;
}
```

触发自动向量化的条件：
1. 内存访问连续（步长为1元素）
2. 循环迭代之间无数据依赖
3. 数组无别名（编译器必须确定 x[] 和 vx[] 不重叠）

SoA 满足所有条件；AoS 的步长为结构体大小（32字节），不满足条件1。

---

## 五、代码深度解析

### 5.1 AoS 版本分析

```cpp
// particles.cpp 第 26-33 行
void update_position_aos(std::vector<ParticleAoS>& particles, float dt) {
    for (auto& p : particles) {
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.z += p.vz * dt;
        // mass 和 charge 被加载到 cache 但不使用！
        // 对于 p.x/vx/y/vy/z/vz 的访问：
        // x 在偏移 0，vx 在偏移 12——同一 cache line 内，不产生额外 miss
        // 但 mass 在偏移 24，charge 在偏移 28——也在同一 cache line
        // 加载粒子时 mass/charge 被带入但完全浪费
    }
}
```

为什么 mass/charge 被浪费？

```
ParticleAoS 内存布局：
  偏移 0:  x    (4B)
  偏移 4:  y    (4B)
  偏移 8:  z    (4B)
  偏移 12: vx   (4B)
  偏移 16: vy   (4B)
  偏移 20: vz   (4B)
  偏移 24: mass (4B)  ← 被带入 cache，但不用
  偏移 28: charge(4B) ← 被带入 cache，但不用
  总计：32 字节

cache line 64B = 2 个粒子
两个粒子的 mass 和 charge（共 16B）= 25% 的 cache line 被浪费
```

### 5.2 SoA 版本分析

```cpp
// particles.cpp 第 50-55 行
void update_position_soa(ParticlesSoA& p, int n, float dt) {
    // 三个独立循环，编译器可以各自向量化
    for (int i = 0; i < n; i++) p.x[i] += p.vx[i] * dt;
    // p.x[] 和 p.vx[] 各自连续 → 每个 cache line 包含 16 个有用的 float
    for (int i = 0; i < n; i++) p.y[i] += p.vy[i] * dt;
    for (int i = 0; i < n; i++) p.z[i] += p.vz[i] * dt;
    // mass[] 和 charge[] 完全不被访问
}
```

每个循环的 cache 行为：

```
for (int i = 0; i < n; i++) p.x[i] += p.vx[i] * dt;

迭代 i=0~15：加载 p.x[0..15]（1 cache line），加载 p.vx[0..15]（1 cache line）
  → 2 次 cache line 加载，16 次操作，完全利用每个 cache line
迭代 i=16~31：加载 p.x[16..31]，加载 p.vx[16..31]
  → 再 2 次 cache line 加载
...

每次 cache miss 覆盖 16 个元素（vs AoS 的 2 个元素）
总 cache miss 次数：2 × N/16 = N/8（vs AoS 的 N/2）
```

### 5.3 bench_ms 和初始化代码

```cpp
// particles.cpp 第 58-68 行
template<typename F>
double bench_ms(F func, int reps = 5) {
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        auto t0 = Clock::now();
        func();
        auto t1 = Clock::now();
        best = std::min(best, ms(t1-t0).count());
    }
    return best;
}
// 5次重复取最小值，消除 OS 调度噪声
```

---

## 六、何时选择 AoS，何时选择 SoA

### 6.1 选择 AoS 的场景

```
场景 1：随机访问单个对象的所有字段
  例：根据 ID 查找粒子，然后读取其所有属性
  AoS 优势：同一对象的所有字段在同一 cache line 内，一次 miss 全部加载

场景 2：字段之间有强关联（总是一起访问）
  例：(x, y, z) 位置始终一起使用
  AoS 优势：关联字段的时间局部性相互增强

场景 3：对象数量少（< 几百个）
  整个数组可能在 L1/L2 内，布局影响微乎其微

场景 4：需要经常创建/删除单个对象
  SoA 的分散数组让单个对象的插入/删除很麻烦

场景 5：序列化/网络传输
  AoS 与对象的自然语义对应，操作方便
```

```cpp
// AoS 适合的代码模式：
ParticleAoS p = find_particle(id);  // 一次 miss，获得全部字段
p.x += p.vx * dt;   // L1 命中
p.y += p.vy * dt;   // L1 命中（同 cache line）
p.z += p.vz * dt;   // L1 命中
apply_force(p);      // 可能用到 mass/charge → L1 命中
```

### 6.2 选择 SoA 的场景

```
场景 1：批量处理所有对象的同一字段（SIMD 计算）
  例：游戏物理引擎每帧更新所有粒子位置
  SoA 优势：连续内存 + SIMD 并行 → 最大吞吐

场景 2：字段之间访问频率差异大
  例：位置每帧更新，质量很少使用
  SoA 优势：高频字段不受低频字段污染

场景 3：机器学习推理（批量矩阵运算）
  各样本的同一特征连续存放 → SoA 天然对齐

场景 4：数据库列存储
  查询通常只涉及少数列 → SoA 最大化 cache 效率
```

```cpp
// SoA 适合的代码模式：
// 每帧的物理更新循环
for (int i = 0; i < n; i++) soa.x[i] += soa.vx[i] * dt;   // 向量化！
for (int i = 0; i < n; i++) soa.y[i] += soa.vy[i] * dt;
for (int i = 0; i < n; i++) soa.z[i] += soa.vz[i] * dt;
// mass[] 和 charge[] 本帧不用 → 完全不加载
```

### 6.3 决策树

```mermaid
graph TD
    A["数据访问模式"] --> B{主要模式？}
    B -->|"随机访问单个对象"| C["AoS"]
    B -->|"批量处理某字段"| D["SoA"]
    B -->|"混合场景"| E{字段访问比例？}
    E -->|"单个对象访问为主"| C
    E -->|"批量处理为主"| D
    E -->|"两者均衡"| F["AoSoA（混合）"]
    C --> G["面向对象设计\n便于单对象操作"]
    D --> H["SIMD 加速\nCache 效率最大化"]
    F --> I["平衡方案\n适合 SIMD 宽度对齐"]
```

---

## 七、混合结构 AoSoA

### 7.1 AoSoA 的定义

AoSoA（Array of Struct of Arrays）：以 SIMD 宽度为分组单位，将 SIMD_WIDTH 个对象的同一字段分组存放：

```
SIMD_WIDTH = 8（AVX2 的 float 宽度）

AoSoA 布局（每组 8 个粒子）：
  ┌─────────────────────────────────────────────────┐
  │ x[0..7]  (32B, 1 AVX2 寄存器)                  │
  │ y[0..7]  (32B)                                  │
  │ z[0..7]  (32B)                                  │
  │ vx[0..7] (32B)                                  │
  │ vy[0..7] (32B)                                  │
  │ vz[0..7] (32B)                                  │
  └─────────────────────────────────────────────────┘
  ┌─────────────────────────────────────────────────┐
  │ x[8..15] (32B)                                  │
  │ ...（下一组 8 个粒子）                           │
  └─────────────────────────────────────────────────┘
```

### 7.2 AoSoA 的实现

```cpp
static const int SIMD_W = 8;  // AVX2 float 宽度

struct ParticleBlock {
    float x[SIMD_W];
    float y[SIMD_W];
    float z[SIMD_W];
    float vx[SIMD_W];
    float vy[SIMD_W];
    float vz[SIMD_W];
    float mass[SIMD_W];
    float charge[SIMD_W];
    // 总计：8 × 8 × 4 = 256 字节 = 4 cache lines
};

std::vector<ParticleBlock> blocks(N / SIMD_W);

// 更新：每块处理 8 个粒子，完美 SIMD
void update_aosoa(std::vector<ParticleBlock>& blocks, float dt) {
    for (auto& blk : blocks) {
        // 编译器自动向量化，或手写 AVX2：
        for (int i = 0; i < SIMD_W; i++) blk.x[i] += blk.vx[i] * dt;
        for (int i = 0; i < SIMD_W; i++) blk.y[i] += blk.vy[i] * dt;
        for (int i = 0; i < SIMD_W; i++) blk.z[i] += blk.vz[i] * dt;
    }
}
```

### 7.3 三种布局的对比

| 特性 | AoS | SoA | AoSoA |
|------|-----|-----|-------|
| 单对象访问效率 | 最好（字段相邻） | 差（字段在不同数组） | 中等（组内相邻） |
| 批量字段操作效率 | 差 | 最好 | 很好 |
| SIMD 向量化难度 | 难 | 容易 | 最容易 |
| 内存局部性 | 随机访问好 | 顺序访问好 | 均衡 |
| 代码复杂度 | 低 | 中 | 高 |
| 游戏引擎使用 | 旧版本 | 现代做法 | ECS 中常见 |

---

## 八、编译器自动向量化分析

### 8.1 确认向量化是否发生

```bash
# 编译时打印向量化报告
g++ -O2 -march=native -fopt-info-vec-all \
    phase03_aos_soa/particles.cpp -o particles_bench 2>&1 | \
    grep -E "vectorized|not vectorized"

# 或查看汇编
g++ -O2 -march=native -S -masm=intel \
    phase03_aos_soa/particles.cpp -o particles.s

# 在汇编中搜索 AVX 指令
grep -E "ymm|vfmadd|vmulps|vaddps" particles.s | head -20
```

### 8.2 向量化的汇编对比

```asm
; SoA update_position_soa 的内层循环（向量化后）：
.loop_soa:
    vmovups ymm0, [p.x + rax]       ; 加载 8 个 x
    vmovups ymm1, [p.vx + rax]      ; 加载 8 个 vx
    vfmadd213ps ymm0, ymm2, ymm0    ; x += vx * dt（8路并行，FMA）
    vmovups [p.x + rax], ymm0       ; 写回 8 个 x
    add rax, 32                      ; 下一组 8 个 float
    cmp rax, n_bytes
    jl .loop_soa

; AoS update_position_aos 的内层循环（无法向量化，标量）：
.loop_aos:
    movss xmm0, [rdi]               ; 加载 p.x（4 字节）
    movss xmm1, [rdi + 12]          ; 加载 p.vx（偏移 12）
    fmadd...                         ; 标量 FMA
    movss [rdi], xmm0               ; 写回 p.x
    add rdi, 32                      ; 下一个粒子（步长 32）
    ...
; 8倍差距（标量 vs AVX2）
```

---

## 九、编译与运行实验

### 9.1 编译

```bash
cd /home/aoi/AWorkSpace/cpp_internals/module03_memory_cache
mkdir -p build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make phase03_aos_soa -j$(nproc)
```

直接编译：

```bash
g++ -O2 -march=native -std=c++17 \
    phase03_aos_soa/particles.cpp \
    -o particles_bench
```

### 9.2 运行与预期输出

```bash
./particles_bench
```

预期输出（N=1,000,000 粒子）：

```
=== Particle System Benchmark (N=1000000) ===
AoS struct size: 32 bytes

AoS update_position:    8.234 ms
SoA update_position:    2.156 ms
Speedup: 3.82x

Explanation:
  AoS: loading 32 bytes/particle, only 24 bytes used (75% efficiency)
  SoA: loading exactly what's needed (100% efficiency)
  SoA arrays also enable auto-vectorization by the compiler.
```

### 9.3 观察加速比的来源

加速比通常来自两个独立的效果：

```
1. Cache 效率提升：
   AoS 有效载荷 75% → SoA 有效载荷 100%
   贡献：~1.33×

2. SIMD 向量化（如果编译器自动向量化）：
   标量（1路）→ AVX2（8路）
   贡献：~4~8×

两者组合：最终加速比可达 3~6×（部分被内存带宽限制）

验证方法：
  - 关闭向量化：-O2 -fno-tree-vectorize → 观察是否只有 1.33× 提升
  - 开启向量化：-O2 -march=native → 观察完整加速比
```

### 9.4 强制对齐版本

```bash
# 确保 SoA 数组是 32 字节对齐（AVX2 最优性能）
# 修改 particles.cpp，将 vector 替换为 aligned_alloc

# 或使用 posix_memalign
float* x_aligned;
posix_memalign((void**)&x_aligned, 32, N * sizeof(float));
```

---

## 十、实际工程中的选择

### 10.1 实体组件系统（ECS）

现代游戏引擎（Unity DOTS、Entt、Flecs）普遍采用 SoA 思想：

```
传统 OOP（AoS）：
  class Entity {
      Transform transform;   // 位置/旋转/缩放
      RigidBody rigidbody;   // 物理体
      Renderer renderer;     // 渲染数据
      AIController ai;       // AI 数据
  };
  std::vector<Entity> entities;

问题：物理更新只需 Transform + RigidBody，
      但每次访问都把 Renderer 和 AIController 也加载进 cache

ECS（组件分离，SoA 思想）：
  std::vector<Transform>   transforms;   // 物理用
  std::vector<RigidBody>   rigidbodies;  // 物理用
  std::vector<Renderer>    renderers;    // 渲染用（物理时不加载）
  std::vector<AIController> ai_ctrls;   // AI 用（物理时不加载）

物理更新：只访问 transforms 和 rigidbodies → cache 100% 有效
```

### 10.2 数据库列存储

```
行存储（AoS）：MySQL/PostgreSQL
  [id|name|age|salary|dept|...] 每行一个记录

列存储（SoA）：ClickHouse/Parquet
  [id0|id1|id2|...] [name0|name1|...] [age0|age1|...] ...

查询 "SELECT AVG(salary) FROM employees WHERE dept='eng'"：
  行存储：扫描所有列（大量无用数据进 cache）
  列存储：只读 salary 列和 dept 列 → cache 效率极高
```

---

## 十一、常见误区

### 11.1 误以为 SoA 总是更快

```cpp
// 单对象随机访问场景：AoS 反而更快！
int id = get_random_particle_id();

// AoS：一次 cache miss，获得全部字段
ParticleAoS& p = particles[id];
float energy = 0.5f * p.mass * (p.vx*p.vx + p.vy*p.vy + p.vz*p.vz);
// mass, vx, vy, vz 在同一 cache line，全部命中

// SoA：多次 cache miss（每个数组独立）
float energy = 0.5f * soa.mass[id] * (soa.vx[id]*soa.vx[id]
             + soa.vy[id]*soa.vy[id] + soa.vz[id]*soa.vz[id]);
// mass, vx, vy, vz 在不同数组，每次都可能 miss
```

### 11.2 SoA 的代码可读性问题

```cpp
// AoS：代码自然，与人类思维一致
p.x += p.vx * dt;   // 直觉：粒子 p 的位置更新

// SoA：代码分散，需要额外的索引管理
x[i] += vx[i] * dt; // 稍不直觉，但高性能

// 解决方案：提供 AoS 视图（通过代理对象）
struct ParticleProxy {
    float& x; float& y; float& z;
    float& vx; float& vy; float& vz;
    ParticleProxy(ParticlesSoA& soa, int i)
        : x(soa.x[i]), y(soa.y[i]), z(soa.z[i])
        , vx(soa.vx[i]), vy(soa.vy[i]), vz(soa.vz[i]) {}
};
```

---

## 十二、总结

### 12.1 核心规律

```
规律 1：批量处理某字段 → SoA（cache 效率 + SIMD）
规律 2：随机访问单对象 → AoS（相关字段在同 cache line）
规律 3：字段访问频率差异大 → SoA（低频字段不污染 cache）
规律 4：需要 SIMD 加速 → SoA（连续内存 + 无需 gather）
规律 5：代码简洁性优先 + 对象少 → AoS
```

### 12.2 性能预期

| 场景 | AoS vs SoA 加速比 | 主要原因 |
|------|-----------------|---------|
| 批量读写全部字段 | ~1× | 相同有效载荷 |
| 批量读写部分字段（75%有效） | ~1.33× | 减少无用传输 |
| 批量 + SIMD 向量化 | ~3~6× | cache 效率 + AVX2 |
| 单对象随机访问 | AoS 快 2~3× | 相关字段聚集 |

### 12.3 设计原则

```
分析访问模式 → 选择数据布局 → 验证加速比
   ↑                                    |
   └────────── 用 perf 测量，不要猜 ────┘
```

---

*上一章：[Phase 02 — 空间/时间局部性与矩阵分块优化](../phase02_locality/README.md)*
*下一章：[Phase 04 — False Sharing 假共享](../phase04_false_sharing/README.md)*
