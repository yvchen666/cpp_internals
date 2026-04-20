#include <cstdio>
#include <vector>

// ============================================================
// Phase 03: 自动向量化 — 什么能被向量化，什么不能
// ============================================================

// 能被向量化 (V1): 无数据依赖，步长固定，简单算术
void add_arrays(const float* __restrict__ a,
                const float* __restrict__ b,
                float* __restrict__ c, int n) {
    // __restrict__ 告诉编译器 a,b,c 无别名 → 可以向量化
    for (int i = 0; i < n; i++)
        c[i] = a[i] + b[i];
    // g++ -O3 -march=native -fopt-info-vec 会输出:
    // "vectorized loop"
}

// 不能被向量化 (V2): 有数据依赖（前缀和）
void prefix_sum(float* a, int n) {
    for (int i = 1; i < n; i++)
        a[i] += a[i-1];  // a[i] 依赖 a[i-1]，无法并行！
}

// 能被向量化 (V3): 用 #pragma ivdep 强制（告诉编译器无依赖）
void conditional_fill(float* a, const float* b, int n) {
    #pragma GCC ivdep
    for (int i = 0; i < n; i++)
        if (b[i] > 0) a[i] = b[i];
        // 条件赋值可能阻止向量化，ivdep 帮助编译器生成 blend 指令
}

int main() {
    int n = 1024;
    std::vector<float> a(n,1), b(n,2), c(n);

    add_arrays(a.data(), b.data(), c.data(), n);
    printf("add_arrays[0] = %.1f (expected 3.0)\n", c[0]);

    prefix_sum(a.data(), n);
    printf("prefix_sum[4] = %.1f (expected 5.0)\n", a[4]);

    return 0;
}
