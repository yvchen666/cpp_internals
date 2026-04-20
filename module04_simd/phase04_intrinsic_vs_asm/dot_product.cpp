#include <gtest/gtest.h>
#include <immintrin.h>
#include <chrono>
#include <vector>
#include <cmath>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

static const int N = 1 << 20;  // 1M floats

// Version 1: Scalar
float dot_scalar(const float* a, const float* b, int n) {
    float s = 0;
    for (int i = 0; i < n; i++) s += a[i] * b[i];
    return s;
}

// Version 2: AVX2 intrinsic
float dot_avx2(const float* a, const float* b, int n) {
    __m256 sum = _mm256_setzero_ps();
    int i = 0;
    for (; i + 8 <= n; i += 8)
        sum = _mm256_fmadd_ps(_mm256_loadu_ps(a+i), _mm256_loadu_ps(b+i), sum);
    // Horizontal sum of 8 floats
    __m128 lo  = _mm256_castps256_ps128(sum);
    __m128 hi  = _mm256_extractf128_ps(sum, 1);
    __m128 s4  = _mm_add_ps(lo, hi);
    __m128 s2  = _mm_hadd_ps(s4, s4);
    __m128 s1  = _mm_hadd_ps(s2, s2);
    float result; _mm_store_ss(&result, s1);
    for (; i < n; i++) result += a[i] * b[i];
    return result;
}

// Version 3: Hand-written AVX2 assembly
float dot_avx2_asm(const float* a, const float* b, int n) {
    float result = 0;
    int m = n & ~7;  // round down to multiple of 8
    asm volatile (
        "vpxor %%ymm0, %%ymm0, %%ymm0\n"  // ymm0 = 0 (accumulator)
        "xor %%rcx, %%rcx\n"               // rcx = i = 0
        "1:\n"
        "cmp %[m], %%ecx\n"
        "jge 2f\n"
        "vmovups (%[a], %%rcx, 4), %%ymm1\n"   // ymm1 = a[i..i+7]
        "vmovups (%[b], %%rcx, 4), %%ymm2\n"   // ymm2 = b[i..i+7]
        "vfmadd231ps %%ymm1, %%ymm2, %%ymm0\n" // ymm0 += ymm1 * ymm2
        "add $8, %%ecx\n"
        "jmp 1b\n"
        "2:\n"
        // Horizontal sum
        "vextractf128 $1, %%ymm0, %%xmm1\n"
        "vaddps %%xmm1, %%xmm0, %%xmm0\n"
        "vhaddps %%xmm0, %%xmm0, %%xmm0\n"
        "vhaddps %%xmm0, %%xmm0, %%xmm0\n"
        "vmovss %%xmm0, %[result]\n"
        "vzeroupper\n"
        : [result] "=m"(result)
        : [a] "r"(a), [b] "r"(b), [m] "r"(m)
        : "rcx", "ymm0", "ymm1", "ymm2", "xmm0", "xmm1", "memory"
    );
    for (int i = m; i < n; i++) result += a[i] * b[i];
    return result;
}

TEST(DotProduct, Correctness) {
    std::vector<float> a(100, 1.f), b(100, 2.f);
    EXPECT_NEAR(dot_scalar(a.data(), b.data(), 100), 200.f, 1e-3f);
    EXPECT_NEAR(dot_avx2(a.data(), b.data(), 100), 200.f, 1e-3f);
    EXPECT_NEAR(dot_avx2_asm(a.data(), b.data(), 100), 200.f, 1e-2f);
}

TEST(DotProduct, Benchmark) {
    std::vector<float> a(N, 1.f), b(N, 2.f);

    auto bench = [&](auto fn, const char* name) {
        volatile float dummy = fn(a.data(), b.data(), N);
        auto t0 = Clock::now();
        for (int r = 0; r < 20; r++) dummy = fn(a.data(), b.data(), N);
        double t = ms(Clock::now()-t0).count() / 20;
        printf("  %-20s %.3f ms\n", name, t);
        (void)dummy;
    };

    printf("\n=== Dot Product Benchmark (N=%d) ===\n", N);
    bench(dot_scalar,   "scalar:");
    bench(dot_avx2,     "avx2 intrinsic:");
    bench(dot_avx2_asm, "avx2 asm:");
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
