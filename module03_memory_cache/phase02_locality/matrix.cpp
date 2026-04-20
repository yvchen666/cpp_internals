#include <iostream>
#include <vector>
#include <chrono>
#include <cstring>
#include <cassert>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

// ============================================================
// Matrix Transpose: naive vs cache-blocked
// ============================================================

static const int N = 1024;  // matrix size
static const int BLOCK = 32; // blocking factor (tune to L1 size)

// Naive transpose: B[j][i] = A[i][j]
// Access pattern for A: row scan (good)
// Access pattern for B: column write (bad — every write is a new cache line)
void transpose_naive(const float* A, float* B, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            B[j * n + i] = A[i * n + j];
}

// Cache-blocked transpose: process BLOCK×BLOCK tiles
// Both A and B tiles fit in L1 cache → high reuse
void transpose_blocked(const float* A, float* B, int n, int block) {
    for (int ii = 0; ii < n; ii += block)
        for (int jj = 0; jj < n; jj += block)
            // Inner tile — stays in L1
            for (int i = ii; i < ii + block && i < n; i++)
                for (int j = jj; j < jj + block && j < n; j++)
                    B[j * n + i] = A[i * n + j];
}

// Verify correctness
void verify_transpose(const float* A, const float* B, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++)
            assert(B[j * n + i] == A[i * n + j]);
}

// ============================================================
// Matrix Multiply: naive vs cache-blocked
// ============================================================

static const int M = 256;  // smaller for multiply (it's O(n^3))
static const int MB = 32;

// Naive: C[i][j] += A[i][k] * B[k][j]
// B is accessed column-by-column → terrible cache behavior
void matmul_naive(const float* A, const float* B, float* C, int n) {
    for (int i = 0; i < n; i++)
        for (int j = 0; j < n; j++) {
            float sum = 0.f;
            for (int k = 0; k < n; k++)
                sum += A[i*n+k] * B[k*n+j];  // B[k][j]: stride-n access!
            C[i*n+j] = sum;
        }
}

// Cache-blocked: tile all three loops
// Each tile of A, B, C fits in L1/L2 → B is reused MB times per tile
void matmul_blocked(const float* A, const float* B, float* C, int n, int block) {
    memset((void*)C, 0, n * n * sizeof(float));
    for (int ii = 0; ii < n; ii += block)
        for (int kk = 0; kk < n; kk += block)
            for (int jj = 0; jj < n; jj += block)
                for (int i = ii; i < ii+block && i < n; i++)
                    for (int k = kk; k < kk+block && k < n; k++) {
                        float a = A[i*n+k];  // hoist A[i][k] out of j loop
                        for (int j = jj; j < jj+block && j < n; j++)
                            C[i*n+j] += a * B[k*n+j];
                    }
}

template<typename F>
double bench_ms(F func, int reps = 3) {
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        auto t0 = Clock::now();
        func();
        auto t1 = Clock::now();
        best = std::min(best, ms(t1-t0).count());
    }
    return best;
}

int main() {
    // ---------- Transpose ----------
    std::vector<float> A(N*N), B(N*N), B2(N*N);
    for (int i = 0; i < N*N; i++) A[i] = (float)i;

    std::cout << "=== Matrix Transpose Benchmark (N=" << N << ") ===" << std::endl;

    double t_naive   = bench_ms([&]{ transpose_naive(A.data(), B.data(), N); });
    double t_blocked = bench_ms([&]{ transpose_blocked(A.data(), B2.data(), N, BLOCK); });

    verify_transpose(A.data(), B.data(), N);
    verify_transpose(A.data(), B2.data(), N);

    printf("  Naive    transpose: %8.2f ms\n", t_naive);
    printf("  Blocked  transpose: %8.2f ms  (block=%d)\n", t_blocked, BLOCK);
    printf("  Speedup: %.1fx\n\n", t_naive / t_blocked);

    // ---------- MatMul ----------
    std::vector<float> MA(M*M), MB_(M*M), MC1(M*M), MC2(M*M);
    for (int i = 0; i < M*M; i++) { MA[i] = (float)(i%100); MB_[i] = (float)((i+1)%100); }

    std::cout << "=== Matrix Multiply Benchmark (N=" << M << ") ===" << std::endl;

    double tm_naive   = bench_ms([&]{ matmul_naive(MA.data(), MB_.data(), MC1.data(), M); });
    double tm_blocked = bench_ms([&]{ matmul_blocked(MA.data(), MB_.data(), MC2.data(), M, MB); });

    // Verify
    for (int i = 0; i < M*M; i++)
        assert(std::abs(MC1[i] - MC2[i]) < 0.01f);

    printf("  Naive   matmul: %8.2f ms\n", tm_naive);
    printf("  Blocked matmul: %8.2f ms  (block=%d)\n", tm_blocked, MB);
    printf("  Speedup: %.1fx\n", tm_naive / tm_blocked);

    std::cout << "\nKey insight: blocked version keeps working set in L1/L2," << std::endl;
    std::cout << "reducing DRAM accesses by ~block factor." << std::endl;

    return 0;
}
