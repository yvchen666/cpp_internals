#include <gtest/gtest.h>
#include <sys/mman.h>
#include <cstring>
#include <unordered_map>
#include "ast.hpp"
#include "parser.hpp"
#include "../phase02_x86_encoding/encoder.hpp"

// ============================================================
// Simple code generator: expr → x86-64 machine code
// Strategy: evaluate via interpreter (the AST eval() methods)
// For a real JIT, we'd generate machine code recursively
// This demo shows the concept with a simple case
// ============================================================

// For demo: JIT-compile "a*2 + b" with fixed args in rdi, rsi
// Returns a function (long)(long a, long b)
void* jit_compile_a_times_2_plus_b() {
    Encoder enc;
    // a in rdi, b in rsi
    // mov rax, rdi     ; rax = a
    // add rax, rdi     ; rax = a + a = a*2
    // add rax, rsi     ; rax = a*2 + b
    // ret
    enc.mov_r64_r64(RAX, RDI);
    enc.add_r64_r64(RAX, RDI);
    enc.add_r64_r64(RAX, RSI);
    enc.ret();

    void* mem = mmap(nullptr, 4096, PROT_READ|PROT_WRITE,
                     MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    memcpy(mem, enc.data(), enc.size());
    mprotect(mem, 4096, PROT_READ|PROT_EXEC);
    return mem;
}

// ============================================================
// Tests
// ============================================================

TEST(ExprJit, AstEval) {
    // Test AST interpreter
    Parser p("a*2 + b");
    auto expr = p.parse_expr();

    std::unordered_map<std::string,int> vars;
    vars["a"] = 5; vars["b"] = 3;
    EXPECT_EQ(expr->eval(vars), 13);  // 5*2 + 3 = 13

    vars["a"] = 0; vars["b"] = 7;
    EXPECT_EQ(expr->eval(vars), 7);
}

TEST(ExprJit, Parser) {
    Parser p("(3 + 4) * 2");
    auto e = p.parse_expr();
    std::unordered_map<std::string,int> vars;
    EXPECT_EQ(e->eval(vars), 14);
}

TEST(ExprJit, JitCompile) {
    // JIT-compiled version of a*2 + b
    typedef long (*fn_t)(long, long);
    fn_t fn = (fn_t)jit_compile_a_times_2_plus_b();

    EXPECT_EQ(fn(5, 3), 13);  // 5*2 + 3 = 13
    EXPECT_EQ(fn(0, 7), 7);
    EXPECT_EQ(fn(10, 0), 20);
}

TEST(ExprJit, ParseComplex) {
    Parser p("x*x - 2*x + 1");
    auto e = p.parse_expr();
    std::unordered_map<std::string,int> vars;
    vars["x"] = 3;
    EXPECT_EQ(e->eval(vars), 4);  // 9 - 6 + 1 = 4
    vars["x"] = 5;
    EXPECT_EQ(e->eval(vars), 16); // 25 - 10 + 1 = 16
}

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
