#pragma once
#include <cstdint>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <atomic>

// ============================================================
// 用 futex 系统调用手写 Mutex
// Linux futex: fast userspace mutex
//   - 无竞争时：纯用户态 atomic CAS，零系统调用！
//   - 有竞争时：陷入内核等待 (FUTEX_WAIT)
// ============================================================

class FutexMutex {
    // 状态:
    //   0 = unlocked
    //   1 = locked, no waiters
    //   2 = locked, has waiters
    std::atomic<int> state_{0};

    static int futex(int* uaddr, int op, int val) {
        return syscall(SYS_futex, uaddr, op, val, nullptr, nullptr, 0);
    }

public:
    void lock() {
        int c = 0;
        // Fast path: CAS 0 → 1 (no contention)
        if (state_.compare_exchange_strong(c, 1,
                std::memory_order_acquire, std::memory_order_relaxed)) {
            return;  // Got the lock! Zero syscalls.
        }

        // Slow path: there's contention
        do {
            // Mark that there are waiters (set state to 2)
            if (c == 2 || state_.compare_exchange_strong(c, 2,
                    std::memory_order_acquire, std::memory_order_relaxed)) {
                // Sleep until state != 2
                futex(reinterpret_cast<int*>(&state_), FUTEX_WAIT, 2);
            }
            c = 0;
        } while (!state_.compare_exchange_strong(c, 2,
                     std::memory_order_acquire, std::memory_order_relaxed));
    }

    void unlock() {
        // Fast path: if state was 1 (no waiters), just set to 0
        if (state_.fetch_sub(1, std::memory_order_release) != 1) {
            // There were waiters: set to 0 and wake one
            state_.store(0, std::memory_order_release);
            futex(reinterpret_cast<int*>(&state_), FUTEX_WAKE, 1);
        }
    }
};
