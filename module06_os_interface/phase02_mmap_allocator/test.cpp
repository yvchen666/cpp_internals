#include <gtest/gtest.h>
#include <cstring>
#include <vector>
#include <chrono>
#include "allocator.hpp"

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

TEST(MmapAllocator, BasicAllocFree) {
    MmapAllocator alloc;

    void* p = alloc.allocate(100);
    ASSERT_NE(p, nullptr);
    memset(p, 0xAB, 100);  // should not crash
    EXPECT_EQ(((uint8_t*)p)[0], 0xABu);

    alloc.deallocate(p);
    alloc.stats();
}

TEST(MmapAllocator, MultipleAllocs) {
    MmapAllocator alloc;
    std::vector<void*> ptrs;

    for (int i = 0; i < 1000; i++) {
        void* p = alloc.allocate(i * 8 + 8);
        ASSERT_NE(p, nullptr);
        *(int*)p = i;
        ptrs.push_back(p);
    }

    // Verify values
    for (int i = 0; i < 1000; i++)
        EXPECT_EQ(*(int*)ptrs[i], i);

    for (void* p : ptrs) alloc.deallocate(p);
}

TEST(MmapAllocator, ReuseAfterFree) {
    MmapAllocator alloc;

    void* p1 = alloc.allocate(64);
    alloc.deallocate(p1);

    // After freeing, next allocation may reuse the same block
    void* p2 = alloc.allocate(64);
    ASSERT_NE(p2, nullptr);
    alloc.deallocate(p2);
}

TEST(MmapAllocator, BenchmarkVsMalloc) {
    const int N = 100000;

    auto t0 = Clock::now();
    {
        MmapAllocator alloc;
        std::vector<void*> ptrs(N);
        for (int i = 0; i < N; i++) ptrs[i] = alloc.allocate(64);
        for (int i = 0; i < N; i++) alloc.deallocate(ptrs[i]);
    }
    double my_ms = ms(Clock::now()-t0).count();

    auto t1 = Clock::now();
    {
        std::vector<void*> ptrs(N);
        for (int i = 0; i < N; i++) ptrs[i] = malloc(64);
        for (int i = 0; i < N; i++) free(ptrs[i]);
    }
    double sys_ms = ms(Clock::now()-t1).count();

    printf("\nAllocator bench (N=%d, 64B each):\n", N);
    printf("  Our mmap allocator: %.2f ms\n", my_ms);
    printf("  System malloc:      %.2f ms\n", sys_ms);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
