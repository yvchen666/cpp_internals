#include <gtest/gtest.h>
#include <sys/mman.h>
#include <cstring>
#include "encoder.hpp"

// Helper: copy encoded bytes to executable memory and cast to function
template<typename Fn>
Fn make_jit_fn(const Encoder& enc) {
    void* mem = mmap(nullptr, 4096, PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    memcpy(mem, enc.data(), enc.size());
    mprotect(mem, 4096, PROT_READ|PROT_EXEC);
    return (Fn)mem;
}

TEST(Encoder, Return42) {
    Encoder enc;
    enc.mov_r32_imm32(EAX, 42);  // mov eax, 42
    enc.ret();                    // ret

    auto fn = make_jit_fn<int(*)()>(enc);
    EXPECT_EQ(fn(), 42);
}

TEST(Encoder, AddTwoArgs) {
    Encoder enc;
    // add(a, b): a in edi, b in esi
    // mov eax, edi; add eax, esi; ret
    enc.mov_r64_r64(RAX, RDI);   // mov rax, rdi
    enc.add_r64_r64(RAX, RSI);   // add rax, rsi
    enc.ret();

    auto fn = make_jit_fn<long(*)(long,long)>(enc);
    EXPECT_EQ(fn(3, 4), 7);
    EXPECT_EQ(fn(-1, 1), 0);
    EXPECT_EQ(fn(100, 200), 300);
}

TEST(Encoder, Multiply) {
    Encoder enc;
    // mul(a, b): imul rax, rdi, rsi... not available directly
    // Use: mov rax, rdi; imul rax, rsi; ret
    enc.mov_r64_r64(RAX, RDI);
    enc.imul_r64_r64(RAX, RSI);
    enc.ret();

    auto fn = make_jit_fn<long(*)(long,long)>(enc);
    EXPECT_EQ(fn(6, 7), 42);
    EXPECT_EQ(fn(3, 3), 9);
}

TEST(Encoder, MovImm64) {
    Encoder enc;
    enc.mov_r64_imm64(RAX, 0x123456789ABCLL);
    enc.ret();

    auto fn = make_jit_fn<long(*)()>(enc);
    EXPECT_EQ(fn(), 0x123456789ABCLL);
}

TEST(Encoder, ByteSequences) {
    // Verify specific byte sequences
    Encoder enc;

    // mov eax, 42 → B8 2A 00 00 00
    enc.mov_r32_imm32(EAX, 42);
    ASSERT_EQ(enc.size(), 5u);
    EXPECT_EQ(enc.data()[0], 0xB8u);
    EXPECT_EQ(enc.data()[1], 42u);

    enc.clear();
    // ret → C3
    enc.ret();
    ASSERT_EQ(enc.size(), 1u);
    EXPECT_EQ(enc.data()[0], 0xC3u);

    enc.clear();
    // mov rax, rdi (REX.W 89 F8): REX=48, opcode=89, ModRM=F8
    enc.mov_r64_r64(RAX, RDI);
    ASSERT_EQ(enc.size(), 3u);
    EXPECT_EQ(enc.data()[0], 0x48u);  // REX.W
    EXPECT_EQ(enc.data()[1], 0x89u);  // MOV r/m64, r64
    EXPECT_EQ(enc.data()[2], 0xF8u);  // ModRM: mod=11 reg=111(rdi) rm=000(rax)
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
