#include <gtest/gtest.h>
#include <immintrin.h>
#include <vector>
#include <chrono>
#include <cmath>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

// ============================================================
// Phase 05: 矩阵乘法 — 4 种优化版本
// ============================================================
static const int N = 256;

// Version 1: 朴素 O(n³)
void matmul_naive(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            float s = 0;
            for (int k = 0; k < n; k++)
                s += A[i*n+k] * B[k*n+j];
            C[i*n+j] = s;
        }
}

// Version 2: Cache blocking
static const int BLOCK = 32;
void matmul_blocked(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) C[i*n+j] = 0;
    for (int ii = 0; ii < n; ii += BLOCK)
        for (int kk = 0; kk < n; kk += BLOCK)
            for (int jj = 0; jj < n; jj += BLOCK)
                for (int i = ii; i < ii+BLOCK && i < n; i++)
                    for (int k = kk; k < kk+BLOCK && k < n; k++) {
                        float a = A[i*n+k];
                        for (int j = jj; j < jj+BLOCK && j < n; j++)
                            C[i*n+j] += a * B[k*n+j];
                    }
}

// Version 3: AVX2 inner loop (8 floats at once)
#ifdef __AVX2__
void matmul_avx2(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) C[i*n+j] = 0;
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < n; k++) {
            __m256 a_bcast = _mm256_set1_ps(A[i*n+k]);  // broadcast A[i][k]
            int j = 0;
            for (; j + 8 <= n; j += 8) {
                __m256 b = _mm256_loadu_ps(&B[k*n+j]);
                __m256 c = _mm256_loadu_ps(&C[i*n+j]);
                c = _mm256_fmadd_ps(a_bcast, b, c);     // c += a * b  (FMA!)
                _mm256_storeu_ps(&C[i*n+j], c);
            }
            for (; j < n; j++) C[i*n+j] += A[i*n+k] * B[k*n+j];
        }
    }
}
#endif

template<typename F>
double bench(F func, const float* A, const float* B, float* C) {
    func(A, B, C, N);  // warmup
    auto t0 = Clock::now();
    for (int r = 0; r < 3; r++) func(A, B, C, N);
    auto t1 = Clock::now();
    return ms(t1-t0).count() / 3;
}

TEST(MatMul, Correctness) {
    std::vector<float> A(N*N), B(N*N), C1(N*N), C2(N*N);
    for (int i = 0; i < N*N; i++) { A[i] = (float)(i%7); B[i] = (float)(i%5); }

    matmul_naive(A.data(), B.data(), C1.data(), N);
    matmul_blocked(A.data(), B.data(), C2.data(), N);

    for (int i = 0; i < N*N; i++)
        ASSERT_NEAR(C1[i], C2[i], 0.01f) << "mismatch at " << i;
}

TEST(MatMul, Benchmark) {
    std::vector<float> A(N*N), B(N*N), C(N*N);
    for (int i = 0; i < N*N; i++) { A[i] = (float)(i%7); B[i] = (float)(i%5); }

    double t_naive   = bench([](const float* a, const float* b, float* c, int n){ matmul_naive(a,b,c,n); },
                             A.data(), B.data(), C.data());
    double t_blocked = bench([](const float* a, const float* b, float* c, int n){ matmul_blocked(a,b,c,n); },
                             A.data(), B.data(), C.data());

    printf("\n=== MatMul Benchmark (N=%d) ===\n", N);
    printf("Naive:   %.2f ms\n", t_naive);
    printf("Blocked: %.2f ms  (%.1fx)\n", t_blocked, t_naive/t_blocked);

#ifdef __AVX2__
    std::vector<float> C_avx(N*N);
    double t_avx = bench([](const float* a, const float* b, float* c, int n){ matmul_avx2(a,b,c,n); },
                          A.data(), B.data(), C_avx.data());
    printf("AVX2:    %.2f ms  (%.1fx)\n", t_avx, t_naive/t_avx);
#endif
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
