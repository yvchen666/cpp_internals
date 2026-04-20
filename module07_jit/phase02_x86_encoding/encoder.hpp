#pragma once
#include <cstdint>
#include <vector>
#include <cstring>

// ============================================================
// Phase 02: x86-64 指令编码器
// 手动编码常用指令的机器码
// ============================================================

// x86-64 寄存器编号
enum Reg64 { RAX=0, RCX=1, RDX=2, RBX=3, RSP=4, RBP=5, RSI=6, RDI=7,
             R8=8,  R9=9,  R10=10, R11=11, R12=12, R13=13, R14=14, R15=15 };
enum Reg32 { EAX=0, ECX=1, EDX=2, EBX=3, ESP=4, EBP=5, ESI=6, EDI=7 };

class Encoder {
    std::vector<uint8_t> code_;

    // REX prefix: 0100WRXB
    // W=1: 64-bit operand size
    // R=1: extend reg field (ModRM.reg bit 3)
    // X=1: extend SIB.index
    // B=1: extend r/m or base field
    uint8_t rex(bool W, bool R, bool X, bool B) {
        return 0x40 | (W<<3) | (R<<2) | (X<<1) | B;
    }

    // ModRM byte: mod(2) reg(3) rm(3)
    uint8_t modrm(uint8_t mod, uint8_t reg, uint8_t rm) {
        return (mod << 6) | ((reg & 7) << 3) | (rm & 7);
    }

public:
    // ---- Emit helpers ----
    void emit(uint8_t b)   { code_.push_back(b); }
    void emit16(uint16_t v){ emit(v); emit(v>>8); }
    void emit32(int32_t v) { emit(v); emit(v>>8); emit(v>>16); emit(v>>24); }
    void emit64(int64_t v) { for(int i=0;i<8;i++) emit((v>>(i*8))&0xFF); }

    // ---- mov reg64, imm64: REX.W B8+rd io ----
    void mov_r64_imm64(Reg64 dst, int64_t imm) {
        bool B = (dst >= R8);
        emit(rex(1, 0, 0, B));          // REX.W (and REX.B if R8-R15)
        emit(0xB8 | (dst & 7));         // B8+rd opcode
        emit64(imm);
    }

    // ---- mov reg32, imm32: [REX] B8+rd id ----
    void mov_r32_imm32(Reg32 dst, int32_t imm) {
        emit(0xB8 | dst);               // B8+rd
        emit32(imm);
    }

    // ---- mov reg64, reg64: REX.W 89 /r ----
    void mov_r64_r64(Reg64 dst, Reg64 src) {
        bool R = (src >= R8), B = (dst >= R8);
        emit(rex(1, R, 0, B));
        emit(0x89);
        emit(modrm(3, src & 7, dst & 7));
    }

    // ---- add reg64, reg64: REX.W 01 /r ----
    void add_r64_r64(Reg64 dst, Reg64 src) {
        emit(rex(1, src>=R8, 0, dst>=R8));
        emit(0x01);
        emit(modrm(3, src & 7, dst & 7));
    }

    // ---- imul reg64, reg64: REX.W 0F AF /r ----
    void imul_r64_r64(Reg64 dst, Reg64 src) {
        emit(rex(1, dst>=R8, 0, src>=R8));
        emit(0x0F); emit(0xAF);
        emit(modrm(3, dst & 7, src & 7));
    }

    // ---- push reg64: [REX.B] 50+rd ----
    void push_r64(Reg64 reg) {
        if (reg >= R8) emit(rex(0,0,0,1));
        emit(0x50 | (reg & 7));
    }

    // ---- pop reg64: [REX.B] 58+rd ----
    void pop_r64(Reg64 reg) {
        if (reg >= R8) emit(rex(0,0,0,1));
        emit(0x58 | (reg & 7));
    }

    // ---- ret ----
    void ret() { emit(0xC3); }

    // ---- nop ----
    void nop() { emit(0x90); }

    // ---- cmp reg64, reg64: REX.W 39 /r ----
    void cmp_r64_r64(Reg64 a, Reg64 b) {
        emit(rex(1, b>=R8, 0, a>=R8));
        emit(0x39);
        emit(modrm(3, b & 7, a & 7));
    }

    // ---- jmp rel8 (short jump) ----
    // Returns offset of the rel8 byte for later patching
    size_t jmp_rel8() {
        emit(0xEB);
        size_t off = code_.size();
        emit(0x00);  // placeholder
        return off;
    }

    // ---- jl rel8 (jump if less, signed) ----
    size_t jl_rel8() {
        emit(0x7C);
        size_t off = code_.size();
        emit(0x00);
        return off;
    }

    // Patch a rel8 jump: set offset to (current_pos - patch_pos - 1)
    void patch_rel8(size_t patch_pos) {
        int8_t offset = (int8_t)(code_.size() - patch_pos - 1);
        code_[patch_pos] = (uint8_t)offset;
    }

    // ---- Access ----
    const uint8_t* data() const { return code_.data(); }
    size_t size() const { return code_.size(); }
    void clear() { code_.clear(); }
};
