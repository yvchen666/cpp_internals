#include <iostream>
#include <vector>
#include <algorithm>
#include <random>
#include <chrono>
#include <numeric>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

static const int N    = 100000;
static const int REPS = 1000;

// ============================================================
// Version 1: Sum elements >= 128  (with branch)
// Predictable when data is sorted, unpredictable when random.
// ============================================================
long sum_branch(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        if (x >= 128) sum += x;  // conditional branch
    return sum;
}

// ============================================================
// Version 2: Branchless — multiply by boolean (0 or 1)
// The compiler may generate: cmovge or similar
// Always executes the same instructions regardless of data.
// ============================================================
long sum_branchless(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        sum += x * (x >= 128);  // no branch: multiply by 0 or 1
    return sum;
}

// Version 3: Branchless using ternary (may generate cmov)
long sum_ternary(const std::vector<int>& arr) {
    long sum = 0;
    for (int x : arr)
        sum += (x >= 128) ? x : 0;
    return sum;
}

template<typename F>
double bench_ms(F func, const std::vector<int>& arr) {
    // Warm up
    volatile long dummy = func(arr);
    (void)dummy;

    auto t0 = Clock::now();
    long result = 0;
    for (int r = 0; r < REPS; r++)
        result += func(arr);
    auto t1 = Clock::now();
    if (result == 0xDEAD) std::cout << result;  // prevent DCE
    return ms(t1-t0).count();
}

int main() {
    std::mt19937 rng(42);
    std::uniform_int_distribution<int> dist(0, 255);

    // Random (unsorted) array
    std::vector<int> unsorted(N);
    for (int& x : unsorted) x = dist(rng);

    // Sorted array (same values, just sorted)
    std::vector<int> sorted = unsorted;
    std::sort(sorted.begin(), sorted.end());

    // Verify all versions give same result
    long r1 = sum_branch(unsorted);
    long r2 = sum_branchless(unsorted);
    long r3 = sum_ternary(unsorted);
    if (r1 != r2 || r1 != r3) {
        std::cerr << "BUG: results differ! " << r1 << " " << r2 << " " << r3 << std::endl;
        return 1;
    }

    std::cout << "=== Branch Prediction Benchmark ===" << std::endl;
    printf("  N=%d, REPS=%d\n\n", N, REPS);

    double t_sorted     = bench_ms(sum_branch,     sorted);
    double t_unsorted   = bench_ms(sum_branch,     unsorted);
    double t_branchless = bench_ms(sum_branchless, unsorted);
    double t_ternary    = bench_ms(sum_ternary,    unsorted);

    printf("Sorted   array (branch):     %8.1f ms\n", t_sorted);
    printf("Unsorted array (branch):     %8.1f ms\n", t_unsorted);
    printf("Unsorted array (branchless): %8.1f ms\n", t_branchless);
    printf("Unsorted array (ternary):    %8.1f ms\n", t_ternary);
    printf("\nBranch misprediction penalty: %.1fx slowdown\n",
           t_unsorted / t_sorted);
    printf("Branchless speedup over unsorted-branch: %.1fx\n",
           t_unsorted / t_branchless);

    std::cout << "\nKey insight:" << std::endl;
    std::cout << "  Sorted data: predictor learns 'first half false, second half true'" << std::endl;
    std::cout << "  Unsorted data: random 50/50 -> predictor fails half the time" << std::endl;
    std::cout << "  Branchless: always same instructions, no prediction needed" << std::endl;
    std::cout << "\nCheck assembly with: g++ -O2 -S -masm=intel branch_bench.cpp" << std::endl;
    std::cout << "Look for 'cmovge' in the branchless version." << std::endl;

    return 0;
}
