#pragma once
#include <cstddef>
extern "C" {
    size_t my_strlen(const char* s);
    void*  my_memcpy(void* dst, const void* src, size_t n);
    void*  my_memset(void* dst, int c, size_t n);
    int    my_strcmp(const char* s1, const char* s2);
}
