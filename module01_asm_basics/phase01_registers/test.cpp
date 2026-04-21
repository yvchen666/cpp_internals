#include <gtest/gtest.h>
#include <cstdint>

// 声明汇编函数
extern "C" {
    int  add_two(int a, int b);
    int  arithmetic_demo(int x);
    long bitops_demo(long x);
    int  loop_sum(int n);
    int  max3(int a, int b, int c);
    int  addressing_modes_demo(int* arr, int i);
    void swap_ints(int* a, int* b);
    long factorial(int n);
}

TEST(AsmBasics, AddTwo) {
    EXPECT_EQ(add_two(3, 4), 7);
    EXPECT_EQ(add_two(-1, 1), 0);
    EXPECT_EQ(add_two(0, 0), 0);
    EXPECT_EQ(add_two(100, -50), 50);
}

TEST(AsmBasics, ArithmeticDemo) {
    // f(x) = x*x + x*2 - 1
    EXPECT_EQ(arithmetic_demo(0), -1);   // 0 + 0 - 1 = -1
    EXPECT_EQ(arithmetic_demo(1), 2);    // 1 + 2 - 1 = 2
    EXPECT_EQ(arithmetic_demo(3), 14);   // 9 + 6 - 1 = 14
    EXPECT_EQ(arithmetic_demo(-2), -1);   // 4 + (-4) - 1 = -1 ... wait: (-2)*(-2)=4, 4+(-4)-1=-1
}

TEST(AsmBasics, LoopSum) {
    EXPECT_EQ(loop_sum(0), 0);
    EXPECT_EQ(loop_sum(1), 1);
    EXPECT_EQ(loop_sum(5), 15);    // 1+2+3+4+5 = 15
    EXPECT_EQ(loop_sum(10), 55);   // 1+...+10 = 55
    EXPECT_EQ(loop_sum(100), 5050);
}

TEST(AsmBasics, Max3) {
    EXPECT_EQ(max3(1, 2, 3), 3);
    EXPECT_EQ(max3(3, 2, 1), 3);
    EXPECT_EQ(max3(2, 3, 1), 3);
    EXPECT_EQ(max3(5, 5, 5), 5);
    EXPECT_EQ(max3(-1, -2, -3), -1);
}

TEST(AsmBasics, AddressingModes) {
    int arr[5] = {10, 20, 30, 40, 50};
    // arr[2] + arr[0] + 100 = 30 + 10 + 100 = 140
    EXPECT_EQ(addressing_modes_demo(arr, 2), 140);
    // arr[0] + arr[0] + 100 = 10 + 10 + 100 = 120
    EXPECT_EQ(addressing_modes_demo(arr, 0), 120);
}

TEST(AsmBasics, Swap) {
    int a = 42, b = 99;
    swap_ints(&a, &b);
    EXPECT_EQ(a, 99);
    EXPECT_EQ(b, 42);
}

TEST(AsmBasics, Factorial) {
    EXPECT_EQ(factorial(0), 1);
    EXPECT_EQ(factorial(1), 1);
    EXPECT_EQ(factorial(5), 120);
    EXPECT_EQ(factorial(10), 3628800);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
