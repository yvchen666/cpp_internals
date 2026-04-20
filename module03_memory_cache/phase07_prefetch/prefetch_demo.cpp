#include <iostream>
#include <vector>
#include <chrono>
#include <random>
#include <algorithm>
#include <numeric>

using Clock = std::chrono::high_resolution_clock;
using ms = std::chrono::duration<double, std::milli>;

static const int N = 1000000;
static const int PREFETCH_DISTANCE = 20;  // tune based on memory latency

// ============================================================
// Linked list node
// ============================================================
struct Node {
    int   value;
    Node* next;
    char  padding[52];  // pad to 64 bytes (1 cache line per node)
                        // simulates real-world nodes with data
};

// Build a linked list of N nodes in random memory order
// (simulates heap fragmentation — nodes are NOT contiguous)
Node* build_random_list(int n) {
    // Allocate nodes in a shuffled order
    std::vector<Node*> ptrs(n);
    for (int i = 0; i < n; i++) ptrs[i] = new Node();

    // Shuffle to randomize memory layout
    std::mt19937 rng(42);
    std::shuffle(ptrs.begin(), ptrs.end(), rng);

    // Link them in traversal order
    for (int i = 0; i < n - 1; i++) {
        ptrs[i]->value = i;
        ptrs[i]->next  = ptrs[i+1];
    }
    ptrs[n-1]->value = n-1;
    ptrs[n-1]->next  = nullptr;
    return ptrs[0];
}

void free_list(Node* head) {
    while (head) {
        Node* next = head->next;
        delete head;
        head = next;
    }
}

// ============================================================
// Version 1: Simple traversal — no prefetch
// Each node->next dereference likely misses cache.
// ============================================================
long traverse_no_prefetch(Node* head) {
    long sum = 0;
    Node* p = head;
    while (p) {
        sum += p->value;
        p = p->next;
    }
    return sum;
}

// ============================================================
// Version 2: Traversal with software prefetch
// Issue prefetch PREFETCH_DISTANCE nodes ahead.
// When we arrive at a node, its data is already in L1/L2.
// ============================================================
long traverse_prefetch(Node* head) {
    long sum = 0;

    // Advance the prefetch pointer PREFETCH_DISTANCE steps ahead
    Node* prefetch_p = head;
    for (int i = 0; i < PREFETCH_DISTANCE && prefetch_p; i++)
        prefetch_p = prefetch_p->next;

    Node* p = head;
    while (p) {
        // Prefetch the node that's PREFETCH_DISTANCE steps ahead
        // rw=0 (read), locality=1 (L2/L3 — don't pollute L1 prematurely)
        if (prefetch_p) {
            __builtin_prefetch(prefetch_p, 0, 1);
            prefetch_p = prefetch_p->next;
        }

        sum += p->value;
        p = p->next;
    }
    return sum;
}

template<typename F>
double bench_ms(F func, Node* head, int reps = 5) {
    long expected = traverse_no_prefetch(head);
    double best = 1e18;
    for (int r = 0; r < reps; r++) {
        auto t0 = Clock::now();
        long result = func(head);
        auto t1 = Clock::now();
        if (result != expected) std::cerr << "BUG: wrong sum!" << std::endl;
        best = std::min(best, ms(t1-t0).count());
    }
    return best;
}

int main() {
    std::cout << "Building linked list (" << N << " nodes, random order)..." << std::endl;
    Node* head = build_random_list(N);

    std::cout << "sizeof(Node) = " << sizeof(Node) << " bytes (1 cache line)" << std::endl;
    std::cout << "PREFETCH_DISTANCE = " << PREFETCH_DISTANCE << " nodes ahead" << std::endl;
    std::cout << std::endl;

    std::cout << "=== Linked List Traversal Benchmark ===" << std::endl;

    double t_no_prefetch = bench_ms(traverse_no_prefetch, head);
    double t_prefetch    = bench_ms(traverse_prefetch,    head);

    printf("Without prefetch: %8.2f ms\n", t_no_prefetch);
    printf("With    prefetch: %8.2f ms  (distance=%d)\n", t_prefetch, PREFETCH_DISTANCE);
    printf("Speedup: %.2fx\n\n", t_no_prefetch / t_prefetch);

    std::cout << "Explanation:" << std::endl;
    std::cout << "  Each node is 1 cache line (64 bytes), randomly placed in heap." << std::endl;
    std::cout << "  Without prefetch: each node->next load stalls for ~200 cycles (DRAM)." << std::endl;
    std::cout << "  With prefetch: DRAM latency is hidden by computing on current node" << std::endl;
    std::cout << "  while the prefetched node loads in background." << std::endl;

    free_list(head);
    return 0;
}
