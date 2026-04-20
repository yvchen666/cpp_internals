#include <gtest/gtest.h>
#include <utility>
#include <vector>
#include <cstdio>

// ============================================================
// Phase 05: 移动语义 / RVO / NRVO
// ============================================================

static int g_copies = 0, g_moves = 0, g_constructs = 0;
static void reset() { g_copies = g_moves = g_constructs = 0; }

struct Resource {
    int* data;
    int  size;

    Resource(int n) : data(new int[n]), size(n) {
        g_constructs++;
        for (int i = 0; i < n; i++) data[i] = i;
    }
    Resource(const Resource& o) : data(new int[o.size]), size(o.size) {
        g_copies++;
        for (int i = 0; i < size; i++) data[i] = o.data[i];
    }
    Resource(Resource&& o) noexcept : data(o.data), size(o.size) {
        g_moves++;
        o.data = nullptr;  // 转移所有权
        o.size = 0;
    }
    ~Resource() { delete[] data; }

    Resource& operator=(Resource&&) noexcept = default;
};

// ============================================================
// RVO: Named Return Value Optimization
// ============================================================
__attribute__((noinline))
Resource make_resource_rvo(int n) {
    Resource r(n);          // 直接在调用方的返回槽构造
    return r;               // RVO: 无拷贝无移动
}

// 阻止 RVO 的情况（返回不同变量）
__attribute__((noinline))
Resource make_resource_no_rvo(bool flag, int n) {
    Resource a(n), b(n);
    if (flag) return a;
    return b;               // 不确定返回哪个，NRVO 可能失败
}

// ============================================================
// std::move 只是 cast，不实际移动
// ============================================================
TEST(MoveRVO, StdMoveIsCast) {
    Resource r(10);
    // std::move(r) 等价于 static_cast<Resource&&>(r)
    // 它不做任何事！只是告诉编译器"这个值可以被移动"
    // 汇编: 没有任何指令（纯编译期操作）

    reset();
    Resource r2 = std::move(r);  // 调用移动构造函数
    EXPECT_EQ(g_moves, 1);       // 只有移动，没有拷贝
    EXPECT_EQ(g_copies, 0);
    EXPECT_EQ(r.data, nullptr);  // r 的资源被"窃取"
}

TEST(MoveRVO, RVO) {
    reset();
    Resource r = make_resource_rvo(100);
    printf("RVO: constructs=%d, copies=%d, moves=%d\n",
           g_constructs, g_copies, g_moves);
    // 理想情况（启用 RVO）: constructs=1, copies=0, moves=0
    EXPECT_EQ(g_constructs, 1);
    EXPECT_EQ(g_copies, 0);
    // moves 可能是 0（完全 RVO）或 1（NRVO）
    EXPECT_EQ(r.size, 100);
}

TEST(MoveRVO, MoveVsCopy) {
    Resource original(1000);  // 1000 ints

    reset();
    Resource copied = original;   // 拷贝：深拷贝所有数据
    EXPECT_EQ(g_copies, 1);
    EXPECT_EQ(copied.size, 1000);

    reset();
    Resource moved = std::move(original);  // 移动：只拷贝指针（O(1)!）
    EXPECT_EQ(g_moves, 1);
    EXPECT_EQ(g_copies, 0);
    EXPECT_EQ(moved.size, 1000);
    EXPECT_EQ(original.data, nullptr);  // original 被掏空
}

TEST(MoveRVO, VectorPushBack) {
    // push_back 可以选择拷贝或移动
    std::vector<Resource> v;
    v.reserve(2);

    reset();
    v.emplace_back(10);          // 直接在 vector 内存上构造（最优）
    EXPECT_EQ(g_constructs, 1);
    EXPECT_EQ(g_copies, 0);
    EXPECT_EQ(g_moves, 0);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
