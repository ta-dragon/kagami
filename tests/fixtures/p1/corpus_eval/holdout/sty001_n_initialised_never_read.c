#include <stddef.h>

#define CHECK(c) do { if (!(c)) return -1; } while (0)

int ready(int *flags, int n)
{
    int *first = flags;
    CHECK(first != NULL);
    int total = 0;
    for (int i = 0; i < n; i++)
        total |= flags[i];
    return total;
}
