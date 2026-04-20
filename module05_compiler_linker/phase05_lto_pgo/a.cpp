// a.cpp — calls function defined in b.cpp
// With LTO, b's function can be inlined into a's code
#include <cstdio>
int compute(int x);  // defined in b.cpp

int main() {
    int result = compute(42);
    printf("compute(42) = %d\n", result);
    return 0;
}
