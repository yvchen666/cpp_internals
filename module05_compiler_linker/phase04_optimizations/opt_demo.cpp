#include <cstdio>

// ============================================================
// Phase 04: 编译器优化展示
// 用 objdump -d -M intel opt_O0 / opt_O2 / opt_O3 对比
// ============================================================

// 常量折叠：编译器在编译期计算 2*3+4 = 10
int constant_folding() {
    return 2 * 3 + 4;  // O2: mov eax, 10 (直接返回10，不计算)
}

// 死代码消除：永远不执行的代码被删除
int dead_code_elimination(int x) {
    if (false) {
        return -1;  // O1+: 这整个 if 块被删除
    }
    return x + 1;
}

// 内联：小函数直接展开，无 call 指令
static inline int add_one(int x) { return x + 1; }

int uses_add_one(int x) {
    return add_one(add_one(x));  // O1+: 直接生成 add edi, 2; mov eax, edi
}

// 尾调用优化：最后的调用可以用 jmp 代替 call+ret
int count_down(int n) {
    if (n <= 0) return 0;
    return count_down(n - 1);  // O2: 可能被优化为循环（尾递归消除）
}

// 循环展开：重复循环体减少循环控制开销
int loop_unroll(const int* arr, int n) {
    int sum = 0;
    for (int i = 0; i < n; i++) sum += arr[i];
    // O3: 可能展开为一次处理 4 或 8 个元素
    return sum;
}

int main() {
    printf("constant_folding() = %d\n", constant_folding());
    printf("dead_code_elim(5)  = %d\n", dead_code_elimination(5));
    printf("uses_add_one(10)   = %d\n", uses_add_one(10));
    printf("count_down(100)    = %d\n", count_down(100));

    int arr[8] = {1,2,3,4,5,6,7,8};
    printf("loop_unroll sum    = %d\n", loop_unroll(arr, 8));
    return 0;
}
