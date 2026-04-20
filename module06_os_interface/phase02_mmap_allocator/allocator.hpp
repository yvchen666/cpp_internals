#pragma once
#include <cstddef>
#include <sys/mman.h>
#include <unistd.h>

// ============================================================
// 基于 mmap 的 freelist 内存分配器
// 设计：大块内存从 mmap 获取，小分配从 freelist 分配
// ============================================================

struct FreeBlock {
    size_t     size;    // 块总大小（含 header）
    FreeBlock* next;    // 下一个空闲块
};

class MmapAllocator {
    static const size_t CHUNK_SIZE = 4 * 1024 * 1024;  // 每次向OS申请 4MB
    FreeBlock* free_list_ = nullptr;
    size_t     total_mmap_ = 0;
    size_t     total_alloc_ = 0;

    void grow() {
        void* mem = mmap(nullptr, CHUNK_SIZE,
                         PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mem == MAP_FAILED) return;
        total_mmap_ += CHUNK_SIZE;
        FreeBlock* blk = (FreeBlock*)mem;
        blk->size = CHUNK_SIZE;
        blk->next = free_list_;
        free_list_ = blk;
    }

    // Align size to 8 bytes
    static size_t align8(size_t n) { return (n + 7) & ~7; }

public:
    void* allocate(size_t n) {
        n = align8(n + sizeof(FreeBlock));  // need space for header

        // First fit search
        FreeBlock** prev = &free_list_;
        FreeBlock*  cur  = free_list_;
        while (cur) {
            if (cur->size >= n) {
                // Split block if remainder is large enough
                if (cur->size >= n + sizeof(FreeBlock) + 8) {
                    FreeBlock* remainder = (FreeBlock*)((char*)cur + n);
                    remainder->size = cur->size - n;
                    remainder->next = cur->next;
                    *prev = remainder;
                    cur->size = n;
                } else {
                    *prev = cur->next;  // take entire block
                }
                total_alloc_ += cur->size;
                return (char*)cur + sizeof(FreeBlock);
            }
            prev = &cur->next;
            cur  = cur->next;
        }
        // No suitable block: grow
        grow();
        if (free_list_) return allocate(n - sizeof(FreeBlock));
        return nullptr;
    }

    void deallocate(void* ptr) {
        if (!ptr) return;
        FreeBlock* blk = (FreeBlock*)((char*)ptr - sizeof(FreeBlock));
        blk->next  = free_list_;
        free_list_ = blk;
        total_alloc_ -= blk->size;
    }

    void stats() const {
        printf("MmapAllocator: mmap'd=%zuMB, active=%zuKB, freelist_head=%p\n",
               total_mmap_ / (1024*1024),
               total_alloc_ / 1024,
               (void*)free_list_);
    }
};
