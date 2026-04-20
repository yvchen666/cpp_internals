#include <gtest/gtest.h>
#include "syscall_wrapper.hpp"
#include <cstring>

TEST(Syscall, WriteToStdout) {
    const char msg[] = "syscall test: write directly\n";
    long n = sys_write(1, msg, strlen(msg));
    EXPECT_EQ(n, (long)strlen(msg));
}

TEST(Syscall, WriteAndRead) {
    // Write to stderr (fd=2)
    const char msg[] = "writing to stderr via syscall\n";
    long n = sys_write(2, msg, strlen(msg));
    EXPECT_GT(n, 0);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
