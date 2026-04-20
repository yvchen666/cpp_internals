# Phase 05 — 内存对齐与 Padding

## 一、对齐规则

C/C++ 的对齐规则（x86-64）：
1. **基本类型的自然对齐**：`int`（4字节）必须在 4 的倍数地址，`double`（8字节）在 8 的倍数地址
2. **结构体成员**：每个成员按自身大小对齐
3. **结构体整体大小**：必须是最大成员大小的倍数（以便数组中每个元素正确对齐）

---

## 二、Padding 示例

```
struct Bad {        struct Good {
  char c;    // 1    int   i;   // 4  [0..3]
  int  i;    // 4    char  c;   // 1  [4]
  char d;    // 1    char  d;   // 1  [5]
};                   short s;   // 2  [6..7]
                  };
```

Bad 的内存布局：
```
[c][pad][pad][pad][i][i][i][i][d][pad][pad][pad]
 0    1    2    3   4   5   6   7   8    9   10  11
sizeof(Bad) = 12 bytes  (浪费 6 字节！)
```

Good 的内存布局：
```
[i][i][i][i][c][d][s][s]
 0   1   2   3   4   5  6  7
sizeof(Good) = 8 bytes
```

**技巧**：按从大到小的顺序排列成员，可最小化 padding。

---

## 三、pahole 工具

```bash
# 安装
sudo apt install pahole

# 编译带调试信息
g++ -g -c alignment.cpp -o alignment.o

# 查看结构体布局
pahole alignment.o

# 输出示例：
# struct Bad {
#     char   c;      /*  0  1 */
#     /* 3 bytes hole */
#     int    i;      /*  4  4 */
#     char   d;      /*  8  1 */
#     /* 3 bytes padding */
#     /* size: 12, cachelines: 1, members: 3 */
#     /* sum members: 6, holes: 1, sum holes: 3 */
#     /* padding: 3 */
# };
```

---

## 四、未对齐访问的代价

`__attribute__((packed))` 强制取消 padding，结构体大小最小化，但：
- x86 支持未对齐访问，但**有性能惩罚**（通常 2-3 倍慢）
- 涉及原子操作时未对齐访问是**未定义行为**
- SIMD 指令（`movaps`）要求 16 字节对齐，未对齐会触发 #GP 异常

---

## 五、运行实验

```bash
./phase05_alignment/alignment_demo
```

输出：
```
=== Struct Layout Demo ===
sizeof(Bad)  = 12, offsetof(c)=0 offsetof(i)=4 offsetof(d)=8
sizeof(Good) = 8,  offsetof(i)=0 offsetof(c)=4 offsetof(d)=5

=== Access Speed (1M reads) ===
Aligned   access: 1.2 ms
Unaligned access: 3.4 ms  (packed struct)
Slowdown: 2.8x
```
