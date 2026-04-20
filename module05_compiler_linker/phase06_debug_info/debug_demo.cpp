#include <cstdio>

// This file demonstrates DWARF debug info
// After building: readelf --debug-dump=line debug_demo | head -50
// addr2line -e debug_demo 0x<address>

void level3(int x) {
    printf("level3: x = %d\n", x);
    // Set a breakpoint here in gdb: b level3
    // gdb knows this is "level3" at line N in debug_demo.cpp
}

void level2(int x) {
    level3(x * 2);
}

void level1(int x) {
    level2(x + 1);
}

int main() {
    level1(5);
    // gdb backtrace would show:
    // #0 level3 (x=12) at debug_demo.cpp:7
    // #1 level2 (x=6)  at debug_demo.cpp:13
    // #2 level1 (x=5)  at debug_demo.cpp:17
    // #3 main ()       at debug_demo.cpp:21
    return 0;
}
