#include <gtest/gtest.h>
#include <cstdint>
#include <cstdio>

// ============================================================
// Phase 02: vtable 布局探索
// ============================================================

// 单继承：Base + Derived
struct Base {
    virtual int func_a() { return 1; }
    virtual int func_b() { return 2; }
    virtual ~Base() {}
    int base_data = 10;
};

struct Derived : Base {
    int func_a() override { return 100; }  // 覆盖
    // func_b 未覆盖
    virtual int func_c() { return 300; }   // 新增虚函数
    int derived_data = 20;
};

// 通过原始指针读取 vtable
struct VTable {
    void* entries[8];  // vtable 是函数指针数组
};

TEST(VTable, Layout) {
    Base b;
    Derived d;

    // vtable 指针存在对象的起始位置（前8字节）
    void* b_vtable_ptr  = *reinterpret_cast<void**>(&b);
    void* d_vtable_ptr  = *reinterpret_cast<void**>(&d);

    // Base 和 Derived 有不同的 vtable
    EXPECT_NE(b_vtable_ptr, d_vtable_ptr);
    printf("Base    vtable @ %p\n", b_vtable_ptr);
    printf("Derived vtable @ %p\n", d_vtable_ptr);
}

TEST(VTable, Dispatch) {
    Base* p = new Derived();

    // 虚函数调用通过 vtable 派发
    EXPECT_EQ(p->func_a(), 100);  // 调用 Derived::func_a
    EXPECT_EQ(p->func_b(), 2);    // 调用 Base::func_b（Derived 未覆盖）

    // 汇编等价于：
    // mov rax, [p]       ; rax = vtable 指针
    // call [rax + 0]     ; call vtable[0] = func_a
    // call [rax + 8]     ; call vtable[1] = func_b

    delete p;
}

TEST(VTable, SizeOf) {
    // 对象包含 vtable 指针（8字节）+ 成员变量
    // Base: vtable(8) + base_data(4) + padding(4) = 16
    EXPECT_EQ(sizeof(Base), 16u);
    // Derived: vtable(8) + base_data(4) + padding? + derived_data(4) = 16 or 20?
    printf("sizeof(Base)    = %zu\n", sizeof(Base));
    printf("sizeof(Derived) = %zu\n", sizeof(Derived));
}

TEST(VTable, VirtualDestructor) {
    // 没有虚析构时，通过 Base* 删除 Derived 对象 = 未定义行为
    // 有虚析构时，正确调用 Derived::~Derived

    struct NonVirtualBase { int x; ~NonVirtualBase() {} };
    struct NonVirtualDerived : NonVirtualBase { int* ptr; };
    // 注意: delete (NonVirtualBase*)new NonVirtualDerived() 是 UB

    // With virtual destructor: safe
    Base* p = new Derived();
    delete p;  // 调用 Derived::~Derived，然后 Base::~Base ✓
    SUCCEED();
}

// ============================================================
// 手动调用 vtable 中的函数（演示 vtable 结构）
// 警告：这是依赖 ABI 的 hack，仅用于学习
// ============================================================
TEST(VTable, ManualDispatch) {
    Derived d;

    // 读取 vtable 指针（对象首8字节）
    uintptr_t* vtable = *reinterpret_cast<uintptr_t**>(&d);

    // vtable 布局（典型GCC ABI）：
    // vtable[-2] = offset to top
    // vtable[-1] = typeinfo pointer
    // vtable[0]  = func_a（覆盖后的版本）
    // vtable[1]  = func_b
    // vtable[2]  = ~Derived (destructors)
    // vtable[3]  = ~Derived (deleting destructor)
    // vtable[4]  = func_c

    printf("vtable[0] = %p  (should be Derived::func_a)\n", (void*)vtable[0]);
    printf("vtable[1] = %p  (should be Base::func_b)\n",    (void*)vtable[1]);

    // 通过 vtable 手动调用 func_a
    typedef int (*func_t)(void*);
    func_t fn_a = reinterpret_cast<func_t>(vtable[0]);
    int result = fn_a(&d);  // 传入 this 指针
    EXPECT_EQ(result, 100);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
