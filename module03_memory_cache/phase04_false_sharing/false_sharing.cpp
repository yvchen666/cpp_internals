#include <iostream>
#include <thread>
#include <vector>
#include <chrono>
#include <atomic>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

static const int NTHREADS = 4;
static const long ITERS = 100000000L;

// ============================================================
// Packed counters: adjacent in memory, share cache lines.
// Multiple threads writing different counters → false sharing.
// ============================================================
struct PackedCounter {
    volatile long value;   // 8 bytes
};

// ============================================================
// Padded counters: each counter occupies a full cache line.
// No false sharing — each core owns its cache line exclusively.
// ============================================================
struct alignas(64) PaddedCounter {
    volatile long value;   // 8 bytes
    char pad[56];          // padding to fill 64-byte cache line
};

// Worker: increment this thread's counter ITERS times
template<typename Counter>
void worker(Counter* counters, int tid) {
    for (long i = 0; i < ITERS; i++)
        counters[tid].value++;
}

template<typename Counter>
double bench(const char* name) {
    std::vector<Counter> counters(NTHREADS);
    for (int i = 0; i < NTHREADS; i++) counters[i].value = 0;

    auto t0 = Clock::now();
    std::vector<std::thread> threads;
    for (int i = 0; i < NTHREADS; i++)
        threads.emplace_back(worker<Counter>, counters.data(), i);
    for (auto& t : threads) t.join();
    auto t1 = Clock::now();

    // Verify
    long total = 0;
    for (int i = 0; i < NTHREADS; i++) total += counters[i].value;
    if (total != (long)NTHREADS * ITERS)
        std::cerr << "ERROR: count mismatch!" << std::endl;

    double elapsed = ms(t1-t0).count();
    printf("  %-20s %8.1f ms  (sizeof Counter = %zu bytes)\n",
           name, elapsed, sizeof(Counter));
    return elapsed;
}

int main() {
    std::cout << "=== False Sharing Benchmark ===" << std::endl;
    printf("  Threads: %d, Iterations per thread: %ld\n\n", NTHREADS, ITERS);

    double t_packed = bench<PackedCounter>("Packed counters:");
    double t_padded = bench<PaddedCounter>("Padded counters:");

    printf("\nSpeedup: %.1fx\n", t_packed / t_padded);

    std::cout << "\nExplanation:" << std::endl;
    std::cout << "  Packed: " << sizeof(PackedCounter)
              << " bytes each -> " << (64/sizeof(PackedCounter))
              << " counters share a cache line" << std::endl;
    std::cout << "  Padded: " << sizeof(PaddedCounter)
              << " bytes each -> 1 counter per cache line" << std::endl;
    std::cout << "  With false sharing, cores fight over the same cache line" << std::endl;
    std::cout << "  even though they write different variables." << std::endl;

    return 0;
}
