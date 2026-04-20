# Phase 01 — 值类型 / 引用 / 指针的代价模型

## 一、三种参数传递方式

```mermaid
graph LR
    subgraph "by value (int f(int x))"
        V1["调用方: mov edi, val"] --> V2["被调方: 本地副本在寄存器/栈"]
        V2 --> V3["修改不影响调用方"]
    end
    subgraph "by reference (int f(int& x))"
        R1["调用方: lea rdi, [val]"] --> R2["被调方: rdi 存地址"]
        R2 --> R3["每次访问: mov eax, [rdi]"]
    end
    subgraph "by pointer (int f(int* x))"
        P1["调用方: lea rdi, [val]\n(与引用完全相同!)"] --> P2["被调方: rdi 存地址"]
    end
```

**关键发现**：引用和指针在汇编层面**完全相同**——都是传地址。
区别只在语言语义（引用不能为 null、不能重新绑定）。

---

## 二、传参汇编对比

```cpp
// by value
int square_val(int x) { return x * x; }
// 汇编:
// imul edi, edi    ; x*x (参数在 edi 中，直接计算)
// mov eax, edi
// ret

// by reference
int square_ref(const int& x) { return x * x; }
// 汇编:
// mov eax, [rdi]   ; 先解引用 (多一次内存访问!)
// imul eax, eax
// ret

// by pointer
int square_ptr(const int* x) { return *x * *x; }
// 汇编: 与 by reference 完全相同
// mov eax, [rdi]
// imul eax, eax
// ret
```

**结论**：对于小类型（int、指针大小），by value 通常更快（省去解引用）。
对于大类型（struct），by reference 更快（省去拷贝）。

---

## 三、Copy Elision / RVO

```cpp
BigObj make_obj() {
    BigObj obj;   // 直接在调用方的内存上构造!
    obj.x = 42;
    return obj;   // 不发生拷贝！
}

BigObj result = make_obj();  // result 和函数内的 obj 是同一块内存
```

RVO（Return Value Optimization）的 ABI 约定：
- 编译器将调用方为返回值分配的内存地址，作为**隐式第一参数**传入
- 函数直接在该地址构造对象，省去拷贝构造

```asm
; make_obj 的汇编（开启 RVO 时）：
; rdi = 调用方为返回值分配的地址（隐式参数）
make_obj:
    mov dword ptr [rdi], 42   ; 直接写到调用方的内存！
    ret                        ; 无拷贝！
```

---

## 四、验证 RVO 是否生效

```bash
# 编译并查看汇编
g++ -O2 -S -masm=intel demo.cpp -o demo.s
grep -A 10 "make_obj" demo.s

# 或用计数器验证
# 如果 copy constructor 调用次数为 0，RVO 生效
```

---

## 五、运行实验

```bash
./phase01_value_ref_ptr/phase01_test
```

输出：
```
[RVO test] BigObj constructed: 1 times, copied: 0 times  <- RVO 生效
[no-RVO]   BigObj constructed: 1 times, copied: 1 times  <- std::move 也只有1次拷贝
```
