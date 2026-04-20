#include <gtest/gtest.h>
#include <immintrin.h>
#include <cmath>

// ============================================================
// Phase 01: SSE2 基础 intrinsic
// ============================================================

// 4 个 float 相加（向量化）
void vec_add(const float* a, const float* b, float* c, int n) {
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128 va = _mm_loadu_ps(a + i);   // 加载 4 个 float
        __m128 vb = _mm_loadu_ps(b + i);
        __m128 vc = _mm_add_ps(va, vb);    // 4 路并行加法
        _mm_storeu_ps(c + i, vc);          // 存储 4 个 float
    }
    // 处理剩余元素
    for (; i < n; i++) c[i] = a[i] + b[i];
}

// 4 float dot product
float dot_product_sse2(const float* a, const float* b, int n) {
    __m128 sum = _mm_setzero_ps();  // sum = {0, 0, 0, 0}
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128 va = _mm_loadu_ps(a + i);
        __m128 vb = _mm_loadu_ps(b + i);
        sum = _mm_add_ps(sum, _mm_mul_ps(va, vb));  // sum += a*b
    }
    // 水平加法：把 sum 的 4 个 float 加在一起
    // sum = {s0, s1, s2, s3}
    sum = _mm_hadd_ps(sum, sum);  // {s0+s1, s2+s3, s0+s1, s2+s3}
    sum = _mm_hadd_ps(sum, sum);  // {s0+s1+s2+s3, ...}
    float result;
    _mm_store_ss(&result, sum);

    // 处理剩余
    for (; i < n; i++) result += a[i] * b[i];
    return result;
}

// 标量版（对比用）
float dot_product_scalar(const float* a, const float* b, int n) {
    float sum = 0;
    for (int i = 0; i < n; i++) sum += a[i] * b[i];
    return sum;
}

// ============================================================
// Tests
// ============================================================
TEST(SSE2, VecAdd) {
    float a[] = {1, 2, 3, 4, 5};
    float b[] = {10, 20, 30, 40, 50};
    float c[5] = {};
    vec_add(a, b, c, 5);
    EXPECT_FLOAT_EQ(c[0], 11.f);
    EXPECT_FLOAT_EQ(c[1], 22.f);
    EXPECT_FLOAT_EQ(c[2], 33.f);
    EXPECT_FLOAT_EQ(c[3], 44.f);
    EXPECT_FLOAT_EQ(c[4], 55.f);
}

TEST(SSE2, DotProduct) {
    float a[8] = {1,2,3,4,5,6,7,8};
    float b[8] = {1,1,1,1,1,1,1,1};
    float expected = dot_product_scalar(a, b, 8);  // 1+2+...+8 = 36
    float sse2_result = dot_product_sse2(a, b, 8);
    EXPECT_NEAR(sse2_result, expected, 1e-4f);
    EXPECT_FLOAT_EQ(expected, 36.f);
}

TEST(SSE2, SetAndLoad) {
    // _mm_set1_ps: broadcast scalar to all 4 lanes
    __m128 v = _mm_set1_ps(3.14f);
    float buf[4];
    _mm_storeu_ps(buf, v);
    for (int i = 0; i < 4; i++)
        EXPECT_FLOAT_EQ(buf[i], 3.14f);
}

TEST(SSE2, Compare) {
    __m128 a = _mm_set_ps(4, 3, 2, 1);  // {1,2,3,4} 注意顺序是从右往左!
    __m128 b = _mm_set1_ps(2.5f);
    // cmpgt: element-wise a > b → all-ones (0xFFFFFFFF) or all-zeros (0x0)
    __m128 mask = _mm_cmpgt_ps(a, b);
    int result = _mm_movemask_ps(mask);  // bit i = sign bit of lane i
    // lanes: [1<2.5=F, 2<2.5=F, 3>2.5=T, 4>2.5=T] → bits = 0b1100 = 12
    EXPECT_EQ(result, 0b1100);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
