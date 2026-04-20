#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <cstring>

// ============================================================
// Phase 06: LD_PRELOAD malloc hook
// 拦截所有 malloc/free，统计分配次数和字节数
//
// 编译为动态库:
//   g++ -shared -fPIC -O2 malloc_hook.cpp -o malloc_hook.so -ldl
// 使用:
//   LD_PRELOAD=./malloc_hook.so ./test_app
// ============================================================

// 获取原始 malloc/free 的函数指针
static void* (*real_malloc)(size_t) = nullptr;
static void  (*real_free)(void*)    = nullptr;
static void* (*real_calloc)(size_t, size_t) = nullptr;

// 统计计数器
static long long total_allocs   = 0;
static long long total_frees    = 0;
static long long total_bytes    = 0;
static int       initialized    = 0;

// 初始化：用 dlsym 找到真实的 malloc/free
static void init() {
    if (initialized) return;
    initialized = 1;
    real_malloc = (void*(*)(size_t))dlsym(RTLD_NEXT, "malloc");
    real_free   = (void(*)(void*))dlsym(RTLD_NEXT, "free");
    real_calloc = (void*(*)(size_t,size_t))dlsym(RTLD_NEXT, "calloc");
    if (!real_malloc || !real_free) {
        fputs("malloc_hook: failed to find real malloc/free\n", stderr);
        abort();
    }
}

// 在 .init_array 中注册 init（dlsym 可能调用 malloc，需要小心）
__attribute__((constructor))
static void on_load() { init(); }

// 在进程退出时打印统计
__attribute__((destructor))
static void on_unload() {
    fprintf(stderr, "\n=== malloc_hook statistics ===\n");
    fprintf(stderr, "  malloc calls:  %lld\n", total_allocs);
    fprintf(stderr, "  free   calls:  %lld\n", total_frees);
    fprintf(stderr, "  total bytes:   %lld\n", total_bytes);
    fprintf(stderr, "  leaked allocs: %lld\n", total_allocs - total_frees);
    fprintf(stderr, "==============================\n");
}

// ============================================================
// Override malloc
// ============================================================
extern "C" void* malloc(size_t size) {
    init();
    void* ptr = real_malloc(size);
    if (ptr) {
        __sync_fetch_and_add(&total_allocs, 1);
        __sync_fetch_and_add(&total_bytes, (long long)size);
    }
    return ptr;
}

extern "C" void free(void* ptr) {
    init();
    if (ptr) __sync_fetch_and_add(&total_frees, 1);
    real_free(ptr);
}

extern "C" void* calloc(size_t nmemb, size_t size) {
    init();
    // calloc可能在dlsym初始化期间被调用，需要特殊处理
    if (!real_calloc) {
        // 用 malloc + memset 代替
        void* p = real_malloc ? real_malloc(nmemb * size) : nullptr;
        if (p) memset(p, 0, nmemb * size);
        return p;
    }
    void* ptr = real_calloc(nmemb, size);
    if (ptr) {
        __sync_fetch_and_add(&total_allocs, 1);
        __sync_fetch_and_add(&total_bytes, (long long)(nmemb * size));
    }
    return ptr;
}
