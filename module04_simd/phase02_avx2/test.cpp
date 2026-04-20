#include <gtest/gtest.h>
#include <immintrin.h>
#include <vector>
#include <chrono>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

// saxpy: y = a*x + y (8 floats at once with AVX2 + FMA)
void saxpy_avx2(float a, const float* x, float* y, int n) {
    __m256 va = _mm256_set1_ps(a);
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256 vx = _mm256_loadu_ps(x + i);
        __m256 vy = _mm256_loadu_ps(y + i);
        vy = _mm256_fmadd_ps(va, vx, vy);   // vy = va*vx + vy (fused multiply-add)
        _mm256_storeu_ps(y + i, vy);
    }
    for (; i < n; i++) y[i] = a * x[i] + y[i];
}

void saxpy_scalar(float a, const float* x, float* y, int n) {
    for (int i = 0; i < n; i++) y[i] = a * x[i] + y[i];
}

TEST(AVX2, Saxpy) {
    int n = 1024;
    std::vector<float> x(n), y1(n), y2(n);
    for (int i = 0; i < n; i++) { x[i] = (float)i; y1[i] = y2[i] = 1.f; }

    saxpy_scalar(2.f, x.data(), y1.data(), n);
    saxpy_avx2(2.f, x.data(), y2.data(), n);

    for (int i = 0; i < n; i++)
        ASSERT_NEAR(y1[i], y2[i], 1e-4f);
}

TEST(AVX2, Benchmark) {
    int n = 1 << 22;  // 4M elements
    std::vector<float> x(n, 1.f), y(n, 0.f);

    auto t0 = Clock::now();
    for (int r = 0; r < 10; r++) saxpy_scalar(2.f, x.data(), y.data(), n);
    double scalar_ms = ms(Clock::now()-t0).count() / 10;

    auto t1 = Clock::now();
    for (int r = 0; r < 10; r++) saxpy_avx2(2.f, x.data(), y.data(), n);
    double avx2_ms = ms(Clock::now()-t1).count() / 10;

    printf("\nsaxpy N=%d: scalar=%.2f ms, avx2=%.2f ms, speedup=%.1fx\n",
           n, scalar_ms, avx2_ms, scalar_ms/avx2_ms);
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
