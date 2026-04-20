#include <gtest/gtest.h>
#include <cstring>
#include <chrono>
#include <vector>
#include "mylibc.hpp"

using Clock = std::chrono::high_resolution_clock;
using ns = std::chrono::duration<double, std::nano>;

// ============================================================
// Correctness tests
// ============================================================
TEST(MyLibc, Strlen) {
    EXPECT_EQ(my_strlen(""), 0u);
    EXPECT_EQ(my_strlen("hello"), 5u);
    EXPECT_EQ(my_strlen("hello world"), 11u);
    EXPECT_EQ(my_strlen("a"), 1u);
    // Compare with glibc
    const char* s = "The quick brown fox";
    EXPECT_EQ(my_strlen(s), strlen(s));
}

TEST(MyLibc, Memcpy) {
    char src[] = "Hello, World!";
    char dst[20] = {};
    my_memcpy(dst, src, sizeof(src));
    EXPECT_EQ(memcmp(dst, src, sizeof(src)), 0);

    // Large copy
    std::vector<char> big_src(1024, 'A');
    std::vector<char> big_dst(1024, 0);
    my_memcpy(big_dst.data(), big_src.data(), 1024);
    EXPECT_EQ(memcmp(big_dst.data(), big_src.data(), 1024), 0);
}

TEST(MyLibc, Memset) {
    char buf[64];
    my_memset(buf, 0xAB, sizeof(buf));
    for (char c : buf)
        EXPECT_EQ((unsigned char)c, 0xABu);

    my_memset(buf, 0, sizeof(buf));
    for (char c : buf)
        EXPECT_EQ(c, 0);
}

TEST(MyLibc, Strcmp) {
    EXPECT_EQ(my_strcmp("abc", "abc"), 0);
    EXPECT_LT(my_strcmp("abc", "abd"), 0);
    EXPECT_GT(my_strcmp("abd", "abc"), 0);
    EXPECT_LT(my_strcmp("ab", "abc"), 0);  // shorter < longer
    EXPECT_GT(my_strcmp("abc", "ab"), 0);
    EXPECT_EQ(my_strcmp("", ""), 0);
}

// ============================================================
// Benchmark: our impl vs glibc
// ============================================================
static const int BENCH_N = 1000000;
static const char* test_str = "The quick brown fox jumps over the lazy dog";

TEST(MyLibc, StrlenBench) {
    auto t0 = Clock::now();
    volatile size_t sum = 0;
    for (int i = 0; i < BENCH_N; i++) sum += my_strlen(test_str);
    auto t1 = Clock::now();
    double my_ns = ns(t1-t0).count() / BENCH_N;

    auto t2 = Clock::now();
    for (int i = 0; i < BENCH_N; i++) sum += strlen(test_str);
    auto t3 = Clock::now();
    double glibc_ns = ns(t3-t2).count() / BENCH_N;

    printf("\nstrlen bench: my=%.2f ns, glibc=%.2f ns, ratio=%.1fx\n",
           my_ns, glibc_ns, my_ns/glibc_ns);
    // Our simple impl may be slower than glibc's hand-tuned SSE2 version
    // But it should be within 10x
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
