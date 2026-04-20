#include <gtest/gtest.h>
#include <sys/mman.h>
#include <cstring>
#include <cstdint>

// ============================================================
// Phase 01: mmap 可执行内存 + 最简 JIT
// ============================================================

// 分配可读写内存，写入机器码，改为可执行，然后调用
class JitBuffer {
    void*  mem_ = nullptr;
    size_t size_;
    size_t pos_ = 0;
public:
    explicit JitBuffer(size_t size = 4096) : size_(size) {
        mem_ = mmap(nullptr, size,
                    PROT_READ | PROT_WRITE,  // 先可写
                    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mem_ == MAP_FAILED) mem_ = nullptr;
    }
    ~JitBuffer() { if (mem_) munmap(mem_, size_); }

    // 写入字节
    void emit(uint8_t byte) {
        ((uint8_t*)mem_)[pos_++] = byte;
    }
    void emit_u32(uint32_t v) {
        for (int i = 0; i < 4; i++) emit((v >> (i*8)) & 0xFF);
    }
    void emit_u64(uint64_t v) {
        for (int i = 0; i < 8; i++) emit((v >> (i*8)) & 0xFF);
    }

    // 写完后改为可执行（W^X：不能同时写和执行）
    bool make_executable() {
        return mprotect(mem_, size_, PROT_READ | PROT_EXEC) == 0;
    }

    // 再次改为可写（如需修改）
    bool make_writable() {
        return mprotect(mem_, size_, PROT_READ | PROT_WRITE) == 0;
    }

    void* ptr() const { return mem_; }
    size_t size() const { return pos_; }
    bool valid() const { return mem_ != nullptr; }
};

// ============================================================
// JIT 函数：返回常量 42
// 生成: mov eax, 42; ret
// ============================================================
TEST(JitHello, Return42) {
    JitBuffer buf;
    ASSERT_TRUE(buf.valid());

    // mov eax, 42  → B8 2A 00 00 00
    buf.emit(0xB8);
    buf.emit_u32(42);
    // ret → C3
    buf.emit(0xC3);

    ASSERT_TRUE(buf.make_executable());

    // Cast to function pointer and call
    typedef int (*fn_t)();
    fn_t fn = (fn_t)buf.ptr();
    int result = fn();

    EXPECT_EQ(result, 42);
    printf("JIT return42() = %d  ✓\n", result);
}

// ============================================================
// JIT 函数：add(a, b) — 两参数相加
// System V ABI: first arg in edi, second in esi
// 生成: lea eax, [edi + esi]; ret
//   或: mov eax, edi; add eax, esi; ret
// ============================================================
TEST(JitHello, Add) {
    JitBuffer buf;
    ASSERT_TRUE(buf.valid());

    // mov eax, edi  → 89 F8
    buf.emit(0x89); buf.emit(0xF8);
    // add eax, esi  → 01 F0
    buf.emit(0x01); buf.emit(0xF0);
    // ret           → C3
    buf.emit(0xC3);

    ASSERT_TRUE(buf.make_executable());

    typedef int (*add_fn_t)(int, int);
    add_fn_t add_fn = (add_fn_t)buf.ptr();

    EXPECT_EQ(add_fn(3, 4), 7);
    EXPECT_EQ(add_fn(10, -3), 7);
    EXPECT_EQ(add_fn(0, 0), 0);
    printf("JIT add(3,4)=%d, add(10,-3)=%d  ✓\n", add_fn(3,4), add_fn(10,-3));
}

// ============================================================
// JIT 函数：factorial(n) — 演示 JIT 生成循环
// ============================================================
TEST(JitHello, Multiply) {
    JitBuffer buf;
    ASSERT_TRUE(buf.valid());

    // imul eax, edi, esi → 不直接支持，用:
    // mov eax, edi    89 F8
    // imul eax, esi   0F AF C6
    // ret             C3
    buf.emit(0x89); buf.emit(0xF8);   // mov eax, edi
    buf.emit(0x0F); buf.emit(0xAF);   // imul eax, ...
    buf.emit(0xC6);                   // ...esi
    buf.emit(0xC3);                   // ret

    ASSERT_TRUE(buf.make_executable());

    typedef int (*mul_fn_t)(int, int);
    mul_fn_t mul = (mul_fn_t)buf.ptr();

    EXPECT_EQ(mul(6, 7), 42);
    EXPECT_EQ(mul(3, 3), 9);
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
