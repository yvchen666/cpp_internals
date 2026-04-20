#pragma once
#include <cstdint>

// ============================================================
// phase04: Inline Assembly 封装常用低级操作
// 语法: asm volatile("指令" : 输出约束 : 输入约束 : clobbered)
//
// 约束字符速查:
//   "r"  = 通用寄存器
//   "m"  = 内存操作数
//   "i"  = 立即数（编译期常量）
//   "=r" = 输出到寄存器（写）
//   "+r" = 输入/输出（读+写）
//   "&r" = early clobber（输出在所有输入读取前被写）
//   "a"  = RAX/EAX  "b"=RBX  "c"=RCX  "d"=RDX
// ============================================================

// ============================================================
// rdtsc: 读取 CPU 时间戳计数器
// 指令: RDTSC — 把 64-bit 计数器分别放入 EDX:EAX
// 用途: 高精度计时（比 clock_gettime 快，但受乱序执行影响）
// ============================================================
inline uint64_t rdtsc() {
    uint32_t lo, hi;
    asm volatile (
        "rdtsc"
        : "=a"(lo),   // 输出: EAX → lo
          "=d"(hi)    // 输出: EDX → hi
        :             // 无输入
        :             // 无额外 clobber（a 和 d 已在输出约束中）
    );
    return ((uint64_t)hi << 32) | lo;
}

// rdtscp: 串行化版本，等待前面的指令完成
// 更准确，但更慢
inline uint64_t rdtscp(uint32_t* cpu_id = nullptr) {
    uint32_t lo, hi, aux;
    asm volatile (
        "rdtscp"
        : "=a"(lo), "=d"(hi), "=c"(aux)
        :
        : // rdtscp 不 clobber 其他寄存器
    );
    if (cpu_id) *cpu_id = aux;
    return ((uint64_t)hi << 32) | lo;
}

// ============================================================
// cpuid: 查询 CPU 信息
// 输入: EAX = leaf，ECX = subleaf
// 输出: EAX, EBX, ECX, EDX
// ============================================================
struct CpuidResult { uint32_t eax, ebx, ecx, edx; };

inline CpuidResult cpuid(uint32_t leaf, uint32_t subleaf = 0) {
    CpuidResult r;
    asm volatile (
        "cpuid"
        : "=a"(r.eax), "=b"(r.ebx), "=c"(r.ecx), "=d"(r.edx)
        : "a"(leaf), "c"(subleaf)
        : // cpuid clobbers eax,ebx,ecx,edx (已在输出约束中)
    );
    return r;
}

// ============================================================
// cmpxchg: Compare and Exchange (原子操作基础)
// 等价于:
//   if (*ptr == expected) { *ptr = desired; return true; }
//   else { expected = *ptr; return false; }
// "lock" 前缀保证原子性
// ============================================================
inline bool atomic_cas(int* ptr, int expected, int desired) {
    bool success;
    asm volatile (
        "lock cmpxchg %[desired], %[mem]"
        : "=@ccz"(success),    // 输出: ZF 标志 → success (ZF=1 表示相等)
          [mem] "+m"(*ptr),    // 内存操作数（可能被修改）
          "=a"(expected)       // EAX 可能被更新为旧值
        : [desired] "r"(desired),
          "a"(expected)        // 输入: EAX = expected
        : "memory"             // 告诉编译器内存可能被修改（barrier）
    );
    return success;
}

// ============================================================
// bsf: Bit Scan Forward — 找最低位的1的位置
// bsr: Bit Scan Reverse — 找最高位的1的位置
// 如果输入为0，ZF=1，结果未定义
// ============================================================
inline int bit_scan_forward(uint32_t x) {
    int result;
    asm volatile (
        "bsf %[src], %[dst]"
        : [dst] "=r"(result)
        : [src] "r"(x)
        : // 只修改 dst，flags 也会被修改但我们不关心
    );
    return result;
}

inline int bit_scan_reverse(uint32_t x) {
    int result;
    asm volatile (
        "bsr %[src], %[dst]"
        : [dst] "=r"(result)
        : [src] "r"(x)
        :
    );
    return result;
}

// ============================================================
// popcnt: Population Count — 统计1的个数
// 比循环移位快很多（单指令）
// ============================================================
inline int popcount(uint64_t x) {
    uint64_t result;
    asm volatile (
        "popcnt %[src], %[dst]"
        : [dst] "=r"(result)
        : [src] "r"(x)
        :
    );
    return (int)result;
}

// ============================================================
// memory barrier: 防止编译器/CPU 重排读写操作
// 用于无锁编程中的顺序保证
// ============================================================

// 编译器 barrier: 只阻止编译器重排，不影响CPU
inline void compiler_barrier() {
    asm volatile ("" ::: "memory");
    // "memory" clobber 告诉编译器:
    // 这条伪指令之后，所有内存状态都可能改变
    // 编译器不能将 barrier 前的写操作移到后面
}

// 完整 memory barrier: 阻止 CPU 乱序执行
inline void full_memory_barrier() {
    asm volatile ("mfence" ::: "memory");
    // mfence: 等待所有 load/store 完成后再继续
}

inline void load_fence()  { asm volatile ("lfence" ::: "memory"); }
inline void store_fence() { asm volatile ("sfence" ::: "memory"); }
