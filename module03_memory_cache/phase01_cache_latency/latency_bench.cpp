#include <iostream>
#include <vector>
#include <chrono>
#include <algorithm>
#include <random>
#include <cstring>

// ============================================================
// Pointer-chasing latency benchmark
// Measures true memory access latency by creating a random
// linked list in memory — defeats hardware prefetchers.
// ============================================================

using Clock = std::chrono::high_resolution_clock;

// Build a random permutation chain in buf[].
// buf[i] = next index to visit. Visiting the chain forces
// each load to wait for the previous result (serialized loads).
static void build_random_chain(std::vector<size_t>& buf) {
    size_t n = buf.size();
    // Start with identity permutation [0,1,2,...,n-1]
    for (size_t i = 0; i < n; i++) buf[i] = i;
    // Fisher-Yates shuffle
    std::mt19937_64 rng(42);
    for (size_t i = n - 1; i > 0; i--) {
        size_t j = rng() % (i + 1);
        std::swap(buf[i], buf[j]);
    }
    // buf now holds a random permutation; use it as a chain:
    // starting from buf[0], visit buf[buf[0]], buf[buf[buf[0]]], ...
    // This creates exactly one cycle covering all elements.
}

// Chase the pointer chain 'iters' times, return average ns/access
static double chase(std::vector<size_t>& chain, size_t iters) {
    size_t idx = 0;
    auto t0 = Clock::now();
    for (size_t i = 0; i < iters; i++) {
        idx = chain[idx];  // serialized load — cannot be pipelined
    }
    auto t1 = Clock::now();
    // prevent optimizer from removing the loop
    if (idx == 0xDEADBEEF) std::cout << idx;
    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return ns / iters;
}

// Sequential scan: sum all elements, measures bandwidth not latency
static double sequential_scan(std::vector<size_t>& buf, size_t iters) {
    volatile size_t sum = 0;
    auto t0 = Clock::now();
    for (size_t it = 0; it < iters; it++) {
        for (size_t i = 0; i < buf.size(); i += 8) {  // stride 8 = 64B = 1 cache line
            sum += buf[i];
        }
    }
    auto t1 = Clock::now();
    double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return ns / (iters * buf.size() / 8);
}

int main() {
    // Test sizes: 1KB, 4KB, 16KB, 64KB, 256KB, 1MB, 4MB, 16MB, 64MB
    size_t sizes[] = {
        1*1024, 4*1024, 16*1024, 64*1024,
        256*1024, 1*1024*1024, 4*1024*1024,
        16*1024*1024, 64*1024*1024
    };

    std::cout << "=== Cache Latency Benchmark (pointer chasing) ===" << std::endl;
    std::cout << "Each element is size_t (8 bytes); chain covers entire buffer." << std::endl;
    std::cout << std::endl;

    // Header
    printf("%-8s  %10s  %10s  %s\n",
           "Size", "Random(ns)", "Seq(ns)", "Likely location");
    printf("%s\n", std::string(60, '-').c_str());

    for (size_t sz : sizes) {
        size_t nelems = sz / sizeof(size_t);
        if (nelems < 8) nelems = 8;

        std::vector<size_t> chain(nelems);
        build_random_chain(chain);

        // Warm up
        chase(chain, 1000);

        // Random (pointer chasing) — true latency
        size_t iters = std::max((size_t)10000, (size_t)(200*1024*1024 / sz));
        double random_ns = chase(chain, iters);

        // Sequential scan — hardware prefetcher kicks in
        size_t seq_iters = std::max((size_t)10, (size_t)(50*1024*1024 / sz));
        double seq_ns = sequential_scan(chain, seq_iters);

        // Guess cache level
        const char* loc = "DRAM";
        if (sz <= 32*1024)        loc = "L1 Cache";
        else if (sz <= 256*1024)  loc = "L2 Cache";
        else if (sz <= 8*1024*1024) loc = "L3 Cache";

        // Human-readable size
        char sizebuf[16];
        if (sz >= 1024*1024) snprintf(sizebuf, sizeof(sizebuf), "%4zuMB", sz/(1024*1024));
        else                 snprintf(sizebuf, sizeof(sizebuf), "%4zuKB", sz/1024);

        printf("%-8s  %10.2f  %10.2f  %s\n",
               sizebuf, random_ns, seq_ns, loc);
    }

    std::cout << std::endl;
    std::cout << "Key insight:" << std::endl;
    std::cout << "  Random latency jumps at cache boundaries (L1→L2→L3→DRAM)." << std::endl;
    std::cout << "  Sequential latency stays low due to hardware prefetcher." << std::endl;
    std::cout << "  The gap between random and sequential = prefetcher effectiveness." << std::endl;

    return 0;
}
