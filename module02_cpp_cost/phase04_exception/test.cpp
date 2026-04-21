#include <gtest/gtest.h>
#include <stdexcept>
#include <chrono>

using Clock = std::chrono::high_resolution_clock;
using ns = std::chrono::duration<double, std::nano>;

// ============================================================
// Phase 04: 异常机制与零开销原则
// ============================================================

// 不抛异常的普通路径 vs 错误码
__attribute__((noinline))
int divide_errcode(int a, int b, int* err) {
    if (b == 0) { if (err) *err = -1; return 0; }
    if (err) *err = 0;
    return a / b;
}

// 抛异常的版本（正常路径零开销，异常路径很慢）
__attribute__((noinline))
int divide_exception(int a, int b) {
    if (b == 0) throw std::runtime_error("division by zero");
    return a / b;
}

// noexcept 版本：告诉编译器不会抛异常
// 编译器可以省略 unwind table 的生成
__attribute__((noinline))
int divide_noexcept(int a, int b) noexcept {
    return a / b;  // 假设 b != 0
}

// ============================================================
// 性能对比：正常路径（不抛异常）
// ============================================================
static const int BENCH_N = 10000000;

TEST(Exception, NormalPathBench) {
    volatile int sum = 0;
    int err;

    auto t0 = Clock::now();
    for (int i = 0; i < BENCH_N; i++)
        sum += divide_errcode(i, 3, &err);
    auto t1 = Clock::now();
    double errcode_ns = ns(t1-t0).count() / BENCH_N;

    auto t2 = Clock::now();
    for (int i = 0; i < BENCH_N; i++) {
        try { sum += divide_exception(i, 3); }
        catch (...) {}
    }
    auto t3 = Clock::now();
    double exception_ns = ns(t3-t2).count() / BENCH_N;

    printf("\nNormal path: errcode=%.2f ns, exception=%.2f ns\n",
           errcode_ns, exception_ns);
    // Zero-cost exceptions: normal path should have similar performance
    // exception mechanism adds overhead only when exception is thrown
}

TEST(Exception, ThrowPathBench) {
    volatile int sum = 0;
    int err;

    auto t0 = Clock::now();
    for (int i = 0; i < 1000; i++) {
        sum += divide_errcode(i, 0, &err);  // 错误路径
    }
    auto t1 = Clock::now();
    double errcode_us = ns(t1-t0).count() / 1000 / 1000;  // microseconds

    auto t2 = Clock::now();
    for (int i = 0; i < 1000; i++) {
        try { sum += divide_exception(i, 0); }
        catch (const std::runtime_error&) { sum++; }
    }
    auto t3 = Clock::now();
    double exception_us = ns(t3-t2).count() / 1000 / 1000;

    printf("Exception path: errcode=%.2f us, throw/catch=%.2f us\n",
           errcode_us, exception_us);
    printf("Throw is ~%.0fx slower than errcode\n", exception_us / errcode_us);
    // throw/catch is typically 1000-10000x slower than error code
}

TEST(Exception, Correctness) {
    EXPECT_EQ(divide_errcode(10, 2, nullptr), 5);  // nullptr ok when no error
    EXPECT_EQ(divide_exception(10, 2), 5);
    EXPECT_THROW(divide_exception(10, 0), std::runtime_error);
    int err;
    divide_errcode(10, 0, &err);
    EXPECT_EQ(err, -1);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
