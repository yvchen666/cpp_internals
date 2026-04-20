#include <gtest/gtest.h>

extern "C" {
    int  sum6(int a, int b, int c, int d, int e, int f);
    int  sum8(int a, int b, int c, int d, int e, int f, int g, int h);
    long stack_frame_demo(int x);
    long red_zone_demo(long x);
}

TEST(CallingConvention, Sum6_RegisterArgs) {
    // All 6 parameters passed in registers (RDI,RSI,RDX,RCX,R8,R9)
    EXPECT_EQ(sum6(1, 2, 3, 4, 5, 6), 21);
    EXPECT_EQ(sum6(0, 0, 0, 0, 0, 0), 0);
    EXPECT_EQ(sum6(10, 10, 10, 10, 10, 10), 60);
}

TEST(CallingConvention, Sum8_StackArgs) {
    // Parameters 7 and 8 are passed on the stack
    EXPECT_EQ(sum8(1, 2, 3, 4, 5, 6, 7, 8), 36);
    EXPECT_EQ(sum8(0, 0, 0, 0, 0, 0, 100, 200), 300);
}

TEST(CallingConvention, StackFrameDemo) {
    // f(x) = (x*2) * (x+10)
    EXPECT_EQ(stack_frame_demo(5),  150);  // 10 * 15 = 150
    EXPECT_EQ(stack_frame_demo(0),  0);    // 0 * 10 = 0
    EXPECT_EQ(stack_frame_demo(3),  78);   // 6 * 13 = 78
}

TEST(CallingConvention, RedZone) {
    EXPECT_EQ(red_zone_demo(5),  10);
    EXPECT_EQ(red_zone_demo(42), 84);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
