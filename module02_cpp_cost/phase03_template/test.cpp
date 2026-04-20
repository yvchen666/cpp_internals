#include <gtest/gtest.h>
#include <vector>
#include <string>

// ============================================================
// Phase 03: 模板实例化与代码膨胀
// ============================================================

// 一个简单的栈模板
// 每种 T 都会生成独立的机器码
template<typename T>
class Stack {
    std::vector<T> data_;
public:
    void push(const T& v) { data_.push_back(v); }
    void pop()            { data_.pop_back(); }
    const T& top() const  { return data_.back(); }
    bool empty() const    { return data_.empty(); }
    size_t size() const   { return data_.size(); }
};

// 多种类型实例化 → 多份机器码
// nm ./phase03_test | grep "Stack" 可以看到所有实例
TEST(Template, IntStack) {
    Stack<int> s;
    s.push(1); s.push(2); s.push(3);
    EXPECT_EQ(s.top(), 3);
    EXPECT_EQ(s.size(), 3u);
    s.pop();
    EXPECT_EQ(s.top(), 2);
}

TEST(Template, DoubleStack) {
    Stack<double> s;  // 独立的实例化，独立的机器码
    s.push(3.14); s.push(2.71);
    EXPECT_DOUBLE_EQ(s.top(), 2.71);
}

TEST(Template, StringStack) {
    Stack<std::string> s;  // 又一份独立的机器码
    s.push("hello"); s.push("world");
    EXPECT_EQ(s.top(), "world");
}

// 代码膨胀的量化：
// g++ -O2 -c test.cpp -o test.o
// nm test.o | grep "Stack" | wc -l  → 实例化的符号数量
// size test.o                        → .text section 大小

TEST(Template, CodeBloat) {
    // 三种类型的 Stack 实例，编译后有三份 push/pop/top 代码
    // 用 nm 查看:
    // nm phase03_test | c++filt | grep "Stack<int>::push"
    // nm phase03_test | c++filt | grep "Stack<double>::push"
    // nm phase03_test | c++filt | grep "Stack<std::string>::push"
    // 三个都会出现 -> 三份独立的机器码

    // 解决方案：类型擦除
    // 比如 vector<int>, vector<double> 都用 vector<void*> 底层实现
    SUCCEED();
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
