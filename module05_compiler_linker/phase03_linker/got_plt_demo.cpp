#include <cstdio>

// This file demonstrates GOT/PLT by calling printf (a dynamically linked function)
// Build and inspect:
//   objdump -d -M intel got_plt_demo | grep -A 5 "printf@plt"
//   objdump -d -R got_plt_demo | grep printf
//
// When printf is called:
//   1. call printf@plt           ; jump to PLT stub
//   2. PLT stub: jmp [GOT entry] ; first call: GOT entry = resolver
//   3. Resolver fills GOT entry with real printf address
//   4. Subsequent calls: GOT entry = real printf → direct jump

int global_x = 42;    // Goes to .data (initialized)
int global_y;         // Goes to .bss  (uninitialized, no space in file)
const int const_z = 99; // Goes to .rodata

extern "C" void my_func() {
    printf("Hello from my_func!\n");
    printf("global_x = %d, const_z = %d\n", global_x, const_z);
}

int main() {
    my_func();

    // Strong vs weak symbol demo
    printf("&global_x = %p\n", (void*)&global_x);
    printf("sizeof(global_y) = 0 in file (BSS), actual = %zu\n", sizeof(global_y));
    return 0;
}
