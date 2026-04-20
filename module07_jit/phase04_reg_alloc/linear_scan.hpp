#pragma once
#include <vector>
#include <algorithm>

// ============================================================
// Phase 04: 线性扫描寄存器分配
// Poletto & Sarkar 1999 算法
//
// 输入: 虚拟寄存器的 live interval [start, end]
// 输出: 每个虚拟寄存器映射到物理寄存器（或 spill 到栈）
// ============================================================

struct Interval {
    int vreg;    // 虚拟寄存器 ID
    int start;   // live range 开始（第一次定义）
    int end;     // live range 结束（最后一次使用）
};

struct Allocation {
    int vreg;
    int preg;    // -1 = spilled to stack, 0..N = physical register
    int spill_slot; // stack slot if spilled
};

class LinearScanAllocator {
    int n_pregs_;  // 可用物理寄存器数量
    int spill_count_ = 0;

    // 当前活跃的 interval（按结束时间排序）
    std::vector<Interval> active_;

    // 可用物理寄存器池
    std::vector<int> free_regs_;

    void expire_old_intervals(const Interval& cur,
                               std::vector<Allocation>& result) {
        // 移除所有在 cur.start 之前结束的活跃 interval
        active_.erase(
            std::remove_if(active_.begin(), active_.end(),
                [&](const Interval& i) {
                    if (i.end < cur.start) {
                        // 找到这个 vreg 的分配，释放其物理寄存器
                        for (auto& a : result) {
                            if (a.vreg == i.vreg && a.preg >= 0) {
                                free_regs_.push_back(a.preg);
                                break;
                            }
                        }
                        return true;
                    }
                    return false;
                }),
            active_.end());
    }

    void spill_at(const Interval& cur, std::vector<Allocation>& result) {
        // 找活跃中结束最晚的 interval 来 spill（选择 spill 代价最小的）
        auto it = std::max_element(active_.begin(), active_.end(),
            [](const Interval& a, const Interval& b){ return a.end < b.end; });

        if (it != active_.end() && it->end > cur.end) {
            // Spill it — 给 cur 分配它的物理寄存器
            int stolen_preg = -1;
            for (auto& a : result) {
                if (a.vreg == it->vreg) { stolen_preg = a.preg; a.preg = -1; a.spill_slot = spill_count_++; break; }
            }
            result.push_back({cur.vreg, stolen_preg, -1});
            active_.erase(it);
            active_.push_back(cur);
        } else {
            // Spill cur
            result.push_back({cur.vreg, -1, spill_count_++});
        }
    }

public:
    explicit LinearScanAllocator(int n_pregs) : n_pregs_(n_pregs) {
        for (int i = 0; i < n_pregs; i++) free_regs_.push_back(i);
    }

    std::vector<Allocation> allocate(std::vector<Interval> intervals) {
        // 按 start 排序
        std::sort(intervals.begin(), intervals.end(),
            [](const Interval& a, const Interval& b){ return a.start < b.start; });

        std::vector<Allocation> result;

        for (const auto& interval : intervals) {
            expire_old_intervals(interval, result);

            if (free_regs_.empty()) {
                spill_at(interval, result);
            } else {
                // Assign a free physical register
                int preg = free_regs_.back();
                free_regs_.pop_back();
                result.push_back({interval.vreg, preg, -1});
                active_.push_back(interval);
                // Keep active sorted by end
                std::sort(active_.begin(), active_.end(),
                    [](const Interval& a, const Interval& b){ return a.end < b.end; });
            }
        }
        return result;
    }

    int spill_count() const { return spill_count_; }
};
