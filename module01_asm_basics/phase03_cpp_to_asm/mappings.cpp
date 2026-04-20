#include <cstdint>
#include <climits>

// ============================================================
// Phase 03: C++ → 汇编映射
// 用 __attribute__((noinline)) 防止函数被内联，确保能在 objdump 中看到
// ============================================================

// --- if/else ---
// 汇编展开：cmp + jXX 实现条件跳转
__attribute__((noinline))
int classify(int x) {
    // 对应汇编:
    // cmp edi, 0
    // jg  .positive   ; if x > 0
    // jl  .negative   ; if x < 0
    // xor eax, eax    ; return 0
    // ret
    if (x > 0) return 1;
    if (x < 0) return -1;
    return 0;
}

// --- for 循环 ---
// 汇编展开：初始化 + 循环体 + inc/cmp/jl
__attribute__((noinline))
int sum_array(const int* arr, int n) {
    // 对应汇编 (O2会展开/向量化, O0更直观):
    // xor eax, eax   ; sum = 0
    // xor ecx, ecx   ; i = 0
    // .loop:
    // add eax, [rdi + rcx*4]
    // inc ecx
    // cmp ecx, esi
    // jl .loop
    int sum = 0;
    for (int i = 0; i < n; i++)
        sum += arr[i];
    return sum;
}

// --- switch（跳转表）---
// 当 case 密集时，编译器生成跳转表
// 汇编：lea 表地址 + jmp [table + rdi*8]
__attribute__((noinline))
const char* day_name(int d) {
    switch (d) {
        case 0: return "Sunday";
        case 1: return "Monday";
        case 2: return "Tuesday";
        case 3: return "Wednesday";
        case 4: return "Thursday";
        case 5: return "Friday";
        case 6: return "Saturday";
        default: return "Unknown";
    }
}

// --- struct 字段访问 ---
// 每个字段访问 = base + offset
struct Point3D {
    float x;    // offset 0
    float y;    // offset 4
    float z;    // offset 8
    int   id;   // offset 12
};              // sizeof = 16

__attribute__((noinline))
float point_length_squared(const Point3D& p) {
    // 对应汇编 (Intel, AT&T 类似):
    // movss xmm0, [rdi+0]   ; x = p.x (offset 0)
    // movss xmm1, [rdi+4]   ; y = p.y (offset 4)
    // movss xmm2, [rdi+8]   ; z = p.z (offset 8)
    // mulss xmm0, xmm0      ; x*x
    // mulss xmm1, xmm1      ; y*y
    // addss xmm0, xmm1
    // mulss xmm2, xmm2      ; z*z
    // addss xmm0, xmm2
    return p.x*p.x + p.y*p.y + p.z*p.z;
}

// --- 虚函数调用 ---
// 汇编：mov rax, [rdi]          ; 加载 vtable 指针（对象首8字节）
//        call [rax + offset]    ; 间接调用（offset = 虚函数在vtable中的位置）
struct Animal {
    virtual int sound() const { return 0; }
    virtual ~Animal() = default;
    int id;
};

struct Dog : Animal {
    int sound() const override { return 1; }  // "woof"
};

struct Cat : Animal {
    int sound() const override { return 2; }  // "meow"
};

__attribute__((noinline))
int make_sound(const Animal& a) {
    // 汇编:
    // mov rax, [rdi]        ; rax = vtable pointer
    // call [rax]            ; call vtable[0] = sound()
    // (rdi 已经是 &a，this 指针正确传入)
    return a.sound();
}

// --- 内联函数（作为对比）---
// 内联后调用方代码里直接展开，没有 call 指令
inline int square(int x) { return x * x; }

__attribute__((noinline))
int use_square(int x) {
    return square(x);  // 可能被内联，查看汇编
}

// ============================================================
// main: 简单验证（真正的验证在 verify.cpp 中）
// ============================================================
int main() {
    return 0;
}
