// b.cpp — small function that benefits from LTO inlining
// Without LTO: a.cpp compiles separately, compute() is a call
// With LTO: the linker can inline compute() into main()
int compute(int x) {
    return x * x + 2 * x + 1;  // (x+1)^2
}
