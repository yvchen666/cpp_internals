#include <iostream>
#include <cstddef>
#include <vector>
#include <chrono>
#include <cstring>
#include <cassert>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

// ============================================================
// Example 1: Bad layout — lots of padding
// ============================================================
struct Bad {
    char c;   // 1 byte at offset 0
              // 3 bytes padding (to align next int to 4)
    int  i;   // 4 bytes at offset 4
    char d;   // 1 byte at offset 8
              // 3 bytes padding (to make sizeof a multiple of 4)
    // Total: 12 bytes, wasting 6 bytes
};

// ============================================================
// Example 2: Good layout — reordered to minimize padding
// ============================================================
struct Good {
    int   i;  // 4 bytes at offset 0
    char  c;  // 1 byte at offset 4
    char  d;  // 1 byte at offset 5
    short s;  // 2 bytes at offset 6 (short is 2-byte aligned)
    // Total: 8 bytes, no waste!
};

// ============================================================
// Example 3: Forced packing (performance penalty!)
// ============================================================
struct __attribute__((packed)) Packed {
    char c;  // offset 0
    int  i;  // offset 1 (UNALIGNED! 4-byte int at odd address)
    char d;  // offset 5
    // Total: 6 bytes — minimum size, but i is unaligned
};

// ============================================================
// Example 4: Explicit alignment
// ============================================================
struct alignas(64) CacheLine {
    int value;
    char pad[60];
    // Occupies exactly one cache line, no false sharing possible
};

// ============================================================
// Access speed comparison
// ============================================================
static const int N = 10000000;

double bench_aligned() {
    std::vector<Good> data(N);
    for (int i = 0; i < N; i++) data[i].i = i;

    volatile int sum = 0;
    auto t0 = Clock::now();
    for (int i = 0; i < N; i++) sum += data[i].i;
    auto t1 = Clock::now();
    return ms(t1-t0).count();
}

double bench_unaligned() {
    // Simulate unaligned access by using packed struct
    std::vector<Packed> data(N);
    for (int i = 0; i < N; i++) data[i].i = i;

    volatile int sum = 0;
    auto t0 = Clock::now();
    for (int i = 0; i < N; i++) sum += data[i].i;  // unaligned read
    auto t1 = Clock::now();
    return ms(t1-t0).count();
}

int main() {
    std::cout << "=== Struct Layout Demo ===" << std::endl;

    printf("sizeof(Bad)      = %2zu bytes\n", sizeof(Bad));
    printf("  offsetof(c)=%zu, offsetof(i)=%zu, offsetof(d)=%zu\n",
           offsetof(Bad,c), offsetof(Bad,i), offsetof(Bad,d));
    printf("  Wasted bytes: %zu\n\n", sizeof(Bad) - (1+4+1));

    printf("sizeof(Good)     = %2zu bytes\n", sizeof(Good));
    printf("  offsetof(i)=%zu, offsetof(c)=%zu, offsetof(d)=%zu, offsetof(s)=%zu\n",
           offsetof(Good,i), offsetof(Good,c), offsetof(Good,d), offsetof(Good,s));
    printf("  Wasted bytes: %zu\n\n", sizeof(Good) - (4+1+1+2));

    printf("sizeof(Packed)   = %2zu bytes (packed, no padding)\n", sizeof(Packed));
    printf("  offsetof(i)=%zu  <-- UNALIGNED (i is at odd address!)\n\n",
           offsetof(Packed,i));

    printf("sizeof(CacheLine)= %2zu bytes (padded to 64 = 1 cache line)\n\n",
           sizeof(CacheLine));

    std::cout << "=== Access Speed (" << N << " reads) ===" << std::endl;

    // Warm up
    bench_aligned(); bench_unaligned();

    double t_aligned   = bench_aligned();
    double t_unaligned = bench_unaligned();

    printf("Aligned   access: %.2f ms\n", t_aligned);
    printf("Unaligned access: %.2f ms (packed struct)\n", t_unaligned);
    printf("Slowdown: %.1fx\n\n", t_unaligned / t_aligned);

    std::cout << "Key takeaways:" << std::endl;
    std::cout << "  1. Reorder struct members largest-to-smallest to minimize padding" << std::endl;
    std::cout << "  2. __attribute__((packed)) saves memory but hurts performance" << std::endl;
    std::cout << "  3. alignas(64) for per-thread data prevents false sharing" << std::endl;
    std::cout << "  4. Use pahole to visualize struct padding: pahole ./alignment_demo" << std::endl;

    return 0;
}
