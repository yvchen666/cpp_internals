#include <gtest/gtest.h>
#include <sys/mman.h>
#include <cstring>
#include "../phase02_x86_encoding/encoder.hpp"
#include "../phase03_expr_jit/ast.hpp"
#include "../phase03_expr_jit/parser.hpp"

// ============================================================
// Phase 05: Mini JIT Engine
// 整合 encoder + parser，编译表达式为机器码并执行
// ============================================================

class MiniJit {
    struct JitFunc {
        void* mem;
        size_t size;
        ~JitFunc() { if(mem) munmap(mem, size); }
    };

    // JIT-compile an expression: fn(long a, long b) -> long
    // Maps variable 'a' -> rdi, 'b' -> rsi
    // Uses rax as accumulator
    void codegen(const Expr* expr, Encoder& enc) {
        if (auto* num = dynamic_cast<const NumberExpr*>(expr)) {
            enc.mov_r64_imm64(RAX, num->value);
        } else if (auto* var = dynamic_cast<const VarExpr*>(expr)) {
            if (var->name == "a")      enc.mov_r64_r64(RAX, RDI);
            else if (var->name == "b") enc.mov_r64_r64(RAX, RSI);
            else                       enc.mov_r64_imm64(RAX, 0);
        } else if (auto* bin = dynamic_cast<const BinOpExpr*>(expr)) {
            // Evaluate rhs first (save to stack), then lhs
            codegen(bin->rhs.get(), enc);
            // push rax (save rhs result)
            enc.push_r64(RAX);  // push rax = 50
            codegen(bin->lhs.get(), enc);
            // pop rcx (restore rhs)
            enc.pop_r64(RCX);   // pop rcx = 58+1 = 59
            // rax = lhs, rcx = rhs
            switch(bin->op) {
                case '+': enc.add_r64_r64(RAX, RCX); break;
                case '-':
                    // sub rax, rcx → 48 29 C8
                    enc.emit(0x48); enc.emit(0x29); enc.emit(0xC8);
                    break;
                case '*': enc.imul_r64_r64(RAX, RCX); break;
                case '/':
                    // idiv: rdx:rax / rcx → rax=quotient
                    // cqo (sign extend rax → rdx:rax): 48 99
                    enc.emit(0x48); enc.emit(0x99);
                    // idiv rcx: 48 F7 F9
                    enc.emit(0x48); enc.emit(0xF7); enc.emit(0xF9);
                    break;
            }
        }
    }

public:
    // Compile expr string to JIT function
    // The function takes (long a, long b) and returns long
    typedef long (*fn_t)(long, long);

    fn_t compile(const std::string& src) {
        Parser parser(src);
        auto ast = parser.parse_expr();

        Encoder enc;
        codegen(ast.get(), enc);
        enc.ret();

        void* mem = mmap(nullptr, 4096, PROT_READ|PROT_WRITE,
                         MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
        memcpy(mem, enc.data(), enc.size());
        mprotect(mem, 4096, PROT_READ|PROT_EXEC);
        return (fn_t)mem;
    }
};

TEST(MiniJit, Constant) {
    MiniJit jit;
    auto fn = jit.compile("42");
    EXPECT_EQ(fn(0, 0), 42);
}

TEST(MiniJit, Variable) {
    MiniJit jit;
    auto fa = jit.compile("a");
    EXPECT_EQ(fa(5, 99), 5);
    auto fb = jit.compile("b");
    EXPECT_EQ(fb(5, 99), 99);
}

TEST(MiniJit, Addition) {
    MiniJit jit;
    auto fn = jit.compile("a + b");
    EXPECT_EQ(fn(3, 4), 7);
    EXPECT_EQ(fn(10, -3), 7);
}

TEST(MiniJit, Multiply) {
    MiniJit jit;
    auto fn = jit.compile("a * b");
    EXPECT_EQ(fn(6, 7), 42);
}

TEST(MiniJit, Complex) {
    MiniJit jit;
    // a*2 + b
    auto fn = jit.compile("a * 2 + b");
    EXPECT_EQ(fn(5, 3), 13);  // 5*2 + 3 = 13
    EXPECT_EQ(fn(0, 7), 7);
}

TEST(MiniJit, Nested) {
    MiniJit jit;
    // (a + b) * (a - b)  = a^2 - b^2
    auto fn = jit.compile("(a + b) * (a - b)");
    EXPECT_EQ(fn(5, 3), 16);  // (5+3)*(5-3) = 8*2 = 16
    EXPECT_EQ(fn(4, 0), 16);  // (4+0)*(4-0) = 4*4 = 16
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
