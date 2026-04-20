#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>

int main() {
    printf("Allocating memory...\n");

    // Direct malloc
    void* p1 = malloc(100);
    void* p2 = malloc(200);
    free(p1);
    // p2 intentionally not freed (leak!)

    // STL containers (use new/delete internally)
    std::vector<int> v(1000);
    std::string s(500, 'x');

    printf("Done. Check stderr for allocation stats.\n");
    return 0;
}
