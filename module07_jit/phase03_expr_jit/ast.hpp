#pragma once
#include <memory>
#include <string>
#include <unordered_map>

// ============================================================
// Phase 03: 表达式 AST
// 支持: 整数常量、变量、二元运算 (+,-,*,/)
// ============================================================

struct Expr {
    virtual ~Expr() = default;
    virtual int eval(const std::unordered_map<std::string,int>& vars) const = 0;
    virtual std::string to_string() const = 0;
};

struct NumberExpr : Expr {
    int value;
    explicit NumberExpr(int v) : value(v) {}
    int eval(const std::unordered_map<std::string,int>&) const override { return value; }
    std::string to_string() const override { return std::to_string(value); }
};

struct VarExpr : Expr {
    std::string name;
    explicit VarExpr(std::string n) : name(std::move(n)) {}
    int eval(const std::unordered_map<std::string,int>& vars) const override {
        auto it = vars.find(name);
        return (it != vars.end()) ? it->second : 0;
    }
    std::string to_string() const override { return name; }
};

struct BinOpExpr : Expr {
    char op;
    std::unique_ptr<Expr> lhs, rhs;
    BinOpExpr(char o, std::unique_ptr<Expr> l, std::unique_ptr<Expr> r)
        : op(o), lhs(std::move(l)), rhs(std::move(r)) {}
    int eval(const std::unordered_map<std::string,int>& vars) const override {
        int l = lhs->eval(vars), r = rhs->eval(vars);
        switch(op) {
            case '+': return l + r;
            case '-': return l - r;
            case '*': return l * r;
            case '/': return r ? l / r : 0;
        }
        return 0;
    }
    std::string to_string() const override {
        return "(" + lhs->to_string() + op + rhs->to_string() + ")";
    }
};
