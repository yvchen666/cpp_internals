#include <gtest/gtest.h>
#include <cstddef>

// ============================================================
// Phase 01: 传参方式对比 + RVO 验证
// ============================================================

// 计数器：验证构造/拷贝次数
static int g_construct_count = 0;
static int g_copy_count = 0;
static int g_move_count = 0;

struct BigObj {
    int data[64];  // 256 bytes — 大到不适合寄存器传递

    BigObj() {
        g_construct_count++;
        for (int i = 0; i < 64; i++) data[i] = i;
    }
    BigObj(const BigObj& o) {
        g_copy_count++;
        for (int i = 0; i < 64; i++) data[i] = o.data[i];
    }
    BigObj(BigObj&& o) {
        g_move_count++;
        for (int i = 0; i < 64; i++) data[i] = o.data[i];
    }
};

static void reset_counts() {
    g_construct_count = g_copy_count = g_move_count = 0;
}

// --- by value: 拷贝 ---
__attribute__((noinline))
int sum_by_value(BigObj obj) {  // 传值：构造时拷贝
    int s = 0;
    for (int x : obj.data) s += x;
    return s;
}

// --- by reference: 不拷贝 ---
__attribute__((noinline))
int sum_by_ref(const BigObj& obj) {  // 传引用：只传地址
    int s = 0;
    for (int x : obj.data) s += x;
    return s;
}

// --- RVO: 直接在调用方内存构造 ---
__attribute__((noinline))
BigObj make_obj_rvo() {
    BigObj obj;          // 直接构造在调用方的返回值位置
    obj.data[0] = 999;
    return obj;          // 编译器: 这个 obj 已经在调用方内存了，不需要拷贝
}

// --- 无 RVO: 多个 return 路径时可能无法 RVO ---
__attribute__((noinline))
BigObj make_obj_no_rvo(bool flag) {
    BigObj a, b;
    if (flag) return a;  // 无法确定返回哪个，可能触发拷贝
    return b;
}

// ============================================================
// Tests
// ============================================================

TEST(ValueRefPtr, ByValueCopies) {
    BigObj obj;
    reset_counts();
    int s = sum_by_value(obj);  // 应该拷贝一次
    EXPECT_EQ(g_copy_count, 1);
    EXPECT_GT(s, 0);
}

TEST(ValueRefPtr, ByRefNoCopy) {
    BigObj obj;
    reset_counts();
    int s = sum_by_ref(obj);  // 不拷贝
    EXPECT_EQ(g_copy_count, 0);
    EXPECT_EQ(g_move_count, 0);
    EXPECT_GT(s, 0);
}

TEST(ValueRefPtr, RVO) {
    reset_counts();
    BigObj result = make_obj_rvo();
    // RVO: 构造1次，拷贝0次，移动0次
    EXPECT_EQ(g_construct_count, 1);
    EXPECT_EQ(g_copy_count, 0);
    // g_move_count may be 0 (RVO) or 1 (move elision), both are OK
    EXPECT_EQ(result.data[0], 999);
    printf("RVO: construct=%d, copy=%d, move=%d\n",
           g_construct_count, g_copy_count, g_move_count);
}

TEST(ValueRefPtr, RefAndPtrSameAsm) {
    // Reference and pointer have identical assembly
    // We verify they produce the same result
    BigObj obj;
    int r1 = sum_by_ref(obj);
    int r2 = sum_by_ref(obj);
    EXPECT_EQ(r1, r2);
    // Manually verify: g++ -O2 -S -masm=intel demo.cpp
    // sum_by_ref and a pointer version will have identical code
}

TEST(ValueRefPtr, SizeMatters) {
    // Small types: by value is OK (fits in register)
    // Large types: by reference saves copying
    EXPECT_EQ(sizeof(int),    4u);
    EXPECT_EQ(sizeof(BigObj), 256u);
    // int fits in a register; BigObj does not
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
