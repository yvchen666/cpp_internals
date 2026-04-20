#include <gtest/gtest.h>
#include <thread>
#include <vector>
#include "futex_mutex.hpp"

TEST(FutexMutex, Correctness) {
    FutexMutex mu;
    int counter = 0;
    const int THREADS = 4, ITERS = 100000;

    std::vector<std::thread> threads;
    for (int i = 0; i < THREADS; i++) {
        threads.emplace_back([&]() {
            for (int j = 0; j < ITERS; j++) {
                mu.lock();
                counter++;
                mu.unlock();
            }
        });
    }
    for (auto& t : threads) t.join();
    EXPECT_EQ(counter, THREADS * ITERS);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
