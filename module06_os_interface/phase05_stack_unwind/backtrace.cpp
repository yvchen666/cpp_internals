#include <cstdio>
#include <cstdlib>
#define UNW_LOCAL_ONLY
#include <libunwind.h>

// ============================================================
// Phase 05: 用 libunwind 手动打印调用栈
// Build: g++ -O0 -g backtrace.cpp -lunwind -o backtrace
// ============================================================

void print_backtrace() {
    unw_cursor_t cursor;
    unw_context_t uc;

    unw_getcontext(&uc);           // 保存当前寄存器状态
    unw_init_local(&cursor, &uc);  // 初始化 unwind 游标

    int frame = 0;
    while (unw_step(&cursor) > 0) {  // 一步一步往上 unwind
        unw_word_t ip, sp;
        unw_get_reg(&cursor, UNW_REG_IP, &ip);  // 获取指令指针
        unw_get_reg(&cursor, UNW_REG_SP, &sp);  // 获取栈指针

        // 获取函数名和偏移量
        char func_name[256] = "<unknown>";
        unw_word_t offset = 0;
        unw_get_proc_name(&cursor, func_name, sizeof(func_name), &offset);

        printf("  #%-2d  0x%014lx  %s+0x%lx  (sp=0x%lx)\n",
               frame++, ip, func_name, offset, sp);
    }
}

// Call chain to demonstrate backtrace
void level_c() {
    printf("=== Backtrace from level_c ===\n");
    print_backtrace();
    printf("\n");
}

void level_b() { level_c(); }
void level_a() { level_b(); }

int main() {
    printf("Demonstrating libunwind backtrace:\n\n");
    level_a();

    printf("Note: for demangled C++ names, use abi::__cxa_demangle()\n");
    printf("      or build with: g++ -g -rdynamic backtrace.cpp -lunwind\n");
    return 0;
}
