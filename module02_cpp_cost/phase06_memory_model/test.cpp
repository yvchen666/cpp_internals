#include <gtest/gtest.h>
#include <atomic>
#include <thread>
#include <vector>

// ============================================================
// Phase 06: C++11 内存模型 / atomic / memory_order
// ============================================================

// ============================================================
// Spinlock using atomic_flag (最简单的无锁 mutex)
// ============================================================
class Spinlock {
    std::atomic_flag flag_ = ATOMIC_FLAG_INIT;
public:
    void lock() {
        // test_and_set 返回旧值：true=已锁，false=成功获得锁
        // 对应 x86 指令: lock xchg al, [flag]
        while (flag_.test_and_set(std::memory_order_acquire)) {
            // spin — 在 x86 上加 _mm_pause() 可减少功耗
        }
        // memory_order_acquire: 保证 lock() 之后的读操作
        // 不会被重排到 lock() 之前
    }
    void unlock() {
        flag_.clear(std::memory_order_release);
        // memory_order_release: 保证 unlock() 之前的写操作
        // 对其他线程可见（在他们 acquire 之后）
        // 对应 x86 指令: mov [flag], 0 (x86 store 自带 release 语义)
    }
};

// ============================================================
// 演示不同 memory_order 对应的 x86 指令
// ============================================================

// relaxed: 最弱，只保证原子性，不保证顺序
// x86: 普通的 mov 指令
void demo_relaxed(std::atomic<int>& x, int val) {
    x.store(val, std::memory_order_relaxed);
    // 汇编: mov [x], val
}

// release: 之前的写对 acquire 方可见
// x86: 普通的 mov 指令（x86 store 自带 release 语义！）
void demo_release(std::atomic<int>& x, int val) {
    x.store(val, std::memory_order_release);
    // 汇编: mov [x], val  (x86 TSO 下 release=relaxed for stores)
}

// seq_cst: 全局顺序一致
// x86: xchg 指令（带隐式 lock 前缀）或 mov + mfence
void demo_seq_cst(std::atomic<int>& x, int val) {
    x.store(val, std::memory_order_seq_cst);
    // 汇编: xchg [x], val  或  mov [x], val + mfence
}

// ============================================================
// 多线程测试：验证 spinlock 的互斥性
// ============================================================
TEST(MemoryModel, SpinlockCorrectness) {
    Spinlock lock;
    int counter = 0;
    const int THREADS = 4;
    const int ITERS   = 100000;

    std::vector<std::thread> threads;
    for (int i = 0; i < THREADS; i++) {
        threads.emplace_back([&]() {
            for (int j = 0; j < ITERS; j++) {
                lock.lock();
                counter++;   // 临界区：只有一个线程能在这里
                lock.unlock();
            }
        });
    }
    for (auto& t : threads) t.join();

    // 如果 spinlock 正确，counter 应该等于 THREADS * ITERS
    EXPECT_EQ(counter, THREADS * ITERS);
}

TEST(MemoryModel, AtomicLoadStore) {
    std::atomic<int> x{0};

    // All stores are atomic — no torn reads possible
    x.store(42, std::memory_order_relaxed);
    EXPECT_EQ(x.load(std::memory_order_relaxed), 42);
}

TEST(MemoryModel, CompareExchange) {
    std::atomic<int> x{10};

    int expected = 10;
    bool ok = x.compare_exchange_strong(expected, 20);
    EXPECT_TRUE(ok);
    EXPECT_EQ(x.load(), 20);

    // Failed CAS: expected is now 20 (updated by CAS on failure)
    // But we pass 10, so it fails
    expected = 10;
    bool fail = x.compare_exchange_strong(expected, 99);
    EXPECT_FALSE(fail);
    EXPECT_EQ(expected, 20);  // CAS updates expected to current value
    EXPECT_EQ(x.load(), 20);  // x unchanged
}

TEST(MemoryModel, MemoryOrderDemo) {
    // On x86, memory_order_relaxed store and release store
    // generate the same instruction (x86 TSO gives free release)
    // Only seq_cst adds a barrier (mfence or xchg)
    std::atomic<int> x{0};
    demo_relaxed(x, 1);
    EXPECT_EQ(x.load(), 1);
    demo_release(x, 2);
    EXPECT_EQ(x.load(), 2);
    demo_seq_cst(x, 3);
    EXPECT_EQ(x.load(), 3);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
