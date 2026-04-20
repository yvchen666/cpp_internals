#include <gtest/gtest.h>
#include <atomic>
#include <thread>
#include "inline_asm.hpp"

TEST(InlineAsm, Rdtsc) {
    uint64_t t1 = rdtsc();
    // Do some work
    volatile int x = 0;
    for (int i = 0; i < 1000; i++) x += i;
    uint64_t t2 = rdtsc();
    EXPECT_GT(t2, t1);  // Time must move forward
    // Should be a few thousand cycles at most
    EXPECT_LT(t2 - t1, 1000000ULL);
}

TEST(InlineAsm, Cpuid) {
    // Leaf 0: maximum leaf + vendor string
    auto r = cpuid(0);
    EXPECT_GE(r.eax, 1u);  // At least leaf 1 exists
    // EBX:EDX:ECX spell the vendor string (e.g. "GenuineIntel")
    // We just check they're non-zero
    EXPECT_NE(r.ebx, 0u);
}

TEST(InlineAsm, CompareAndSwap) {
    int val = 42;

    // Successful CAS: expected matches
    bool ok = atomic_cas(&val, 42, 99);
    EXPECT_TRUE(ok);
    EXPECT_EQ(val, 99);

    // Failed CAS: expected doesn't match
    bool fail = atomic_cas(&val, 42, 0);  // val is 99, not 42
    EXPECT_FALSE(fail);
    EXPECT_EQ(val, 99);  // unchanged
}

TEST(InlineAsm, BitScanForward) {
    // bsf finds the position of the lowest set bit
    EXPECT_EQ(bit_scan_forward(1),    0);  // bit 0
    EXPECT_EQ(bit_scan_forward(2),    1);  // bit 1
    EXPECT_EQ(bit_scan_forward(4),    2);  // bit 2
    EXPECT_EQ(bit_scan_forward(0x80), 7);  // bit 7
    EXPECT_EQ(bit_scan_forward(0x100), 8); // bit 8
    EXPECT_EQ(bit_scan_forward(0b1100), 2); // lowest 1 is at bit 2
}

TEST(InlineAsm, BitScanReverse) {
    // bsr finds the position of the highest set bit
    EXPECT_EQ(bit_scan_reverse(1),    0);  // highest bit is bit 0
    EXPECT_EQ(bit_scan_reverse(2),    1);  // highest bit is bit 1
    EXPECT_EQ(bit_scan_reverse(0xFF), 7);  // highest bit is bit 7
    EXPECT_EQ(bit_scan_reverse(0x100), 8); // bit 8
}

TEST(InlineAsm, Popcount) {
    EXPECT_EQ(popcount(0),    0);
    EXPECT_EQ(popcount(1),    1);
    EXPECT_EQ(popcount(0xFF), 8);
    EXPECT_EQ(popcount(0xFFFFFFFFFFFFFFFFULL), 64);
    EXPECT_EQ(popcount(0xAAAAAAAAAAAAAAAAULL), 32); // alternating bits
}

TEST(InlineAsm, MemoryBarrier) {
    // Barriers don't change program logic, just ordering
    // This test just verifies they compile and run without crashing
    int x = 1;
    compiler_barrier();
    x = 2;
    full_memory_barrier();
    x = 3;
    EXPECT_EQ(x, 3);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
