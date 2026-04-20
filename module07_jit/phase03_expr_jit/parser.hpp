#pragma once
#include <string>
#include <memory>
#include <stdexcept>
#include "ast.hpp"

// ============================================================
// Recursive descent parser for arithmetic expressions
// Grammar:
//   expr   = term (('+' | '-') term)*
//   term   = factor (('*' | '/') factor)*
//   factor = number | variable | '(' expr ')'
// ============================================================

class Parser {
    const std::string& src_;
    size_t pos_ = 0;

    void skip_spaces() {
        while (pos_ < src_.size() && src_[pos_] == ' ') pos_++;
    }

    char peek() { skip_spaces(); return pos_ < src_.size() ? src_[pos_] : 0; }
    char consume() { return src_[pos_++]; }

    std::unique_ptr<Expr> parse_factor() {
        skip_spaces();
        if (peek() == '(') {
            consume();  // '('
            auto e = parse_expr();
            skip_spaces();
            if (peek() == ')') consume();
            return e;
        }
        if (isdigit(peek()) || peek() == '-') {
            int sign = 1;
            if (peek() == '-') { sign = -1; consume(); }
            int val = 0;
            while (isdigit(peek())) val = val * 10 + (consume() - '0');
            return std::unique_ptr<Expr>(new NumberExpr(sign * val));
        }
        if (isalpha(peek()) || peek() == '_') {
            std::string name;
            while (isalnum(peek()) || peek() == '_') name += consume();
            return std::unique_ptr<Expr>(new VarExpr(name));
        }
        throw std::runtime_error("Unexpected character");
    }

    std::unique_ptr<Expr> parse_term() {
        auto lhs = parse_factor();
        skip_spaces();
        while (peek() == '*' || peek() == '/') {
            char op = consume();
            auto rhs = parse_factor();
            lhs = std::unique_ptr<Expr>(new BinOpExpr(op, std::move(lhs), std::move(rhs)));
            skip_spaces();
        }
        return lhs;
    }

public:
    explicit Parser(const std::string& src) : src_(src) {}

    std::unique_ptr<Expr> parse_expr() {
        auto lhs = parse_term();
        skip_spaces();
        while (peek() == '+' || peek() == '-') {
            char op = consume();
            auto rhs = parse_term();
            lhs = std::unique_ptr<Expr>(new BinOpExpr(op, std::move(lhs), std::move(rhs)));
            skip_spaces();
        }
        return lhs;
    }
};
