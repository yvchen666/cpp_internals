#include <gtest/gtest.h>
#include <algorithm>
#include "linear_scan.hpp"

TEST(RegAlloc, NoSpill) {
    // 4 virtual regs, 4 physical regs — should fit without spill
    // v0: [0, 5], v1: [1, 3], v2: [2, 4], v3: [6, 8]
    LinearScanAllocator alloc(4);
    std::vector<Interval> intervals = {
        {0, 0, 5}, {1, 1, 3}, {2, 2, 4}, {3, 6, 8}
    };
    auto result = alloc.allocate(intervals);

    EXPECT_EQ(result.size(), 4u);
    // All should have valid physical registers (no spill)
    for (const auto& a : result) {
        EXPECT_GE(a.preg, 0) << "vreg " << a.vreg << " was spilled unexpectedly";
    }
    EXPECT_EQ(alloc.spill_count(), 0);
}

TEST(RegAlloc, SpillRequired) {
    // 4 virtual regs all live at the same time, only 2 physical regs
    LinearScanAllocator alloc(2);
    std::vector<Interval> intervals = {
        {0, 0, 10}, {1, 1, 9}, {2, 2, 8}, {3, 3, 7}
    };
    auto result = alloc.allocate(intervals);

    EXPECT_EQ(result.size(), 4u);

    int assigned = 0, spilled = 0;
    for (const auto& a : result) {
        if (a.preg >= 0) assigned++;
        else spilled++;
    }
    EXPECT_EQ(assigned, 2);  // Only 2 can be in registers
    EXPECT_EQ(spilled, 2);   // 2 must be spilled
    EXPECT_EQ(alloc.spill_count(), 2);
}

TEST(RegAlloc, NonOverlapping) {
    // Sequential intervals — only 1 physical register needed
    LinearScanAllocator alloc(1);
    std::vector<Interval> intervals = {
        {0, 0, 2}, {1, 3, 5}, {2, 6, 8}
    };
    auto result = alloc.allocate(intervals);
    // All can share the single register (they don't overlap)
    for (const auto& a : result) {
        EXPECT_EQ(a.preg, 0) << "vreg " << a.vreg << " should reuse reg 0";
    }
    EXPECT_EQ(alloc.spill_count(), 0);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
