#include <cstdio>
#include <cstring>

// 带宏、模板、内联的示例文件
// 用 g++ -save-temps -masm=intel example.cpp 保留所有中间产物

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define SQUARE(x) ((x) * (x))

// 模板函数
template<typename T>
T add(T a, T b) { return a + b; }

// 内联函数
inline int cube(int x) { return x * x * x; }

int global_var = 42;
const char* global_str = "Hello from .rodata";

int main() {
    int a = MAX(3, 7);
    int b = SQUARE(5);
    int c = add(a, b);
    int d = cube(3);

    printf("MAX(3,7)=%d SQUARE(5)=%d add=%d cube(3)=%d\n", a, b, c, d);
    printf("%s\n", global_str);
    return 0;
}
