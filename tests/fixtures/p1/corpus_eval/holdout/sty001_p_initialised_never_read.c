#include <stddef.h>

int ready(int *flags, int n)
{
    int *first = flags;
    int total = 0;
    for (int i = 0; i < n; i++)
        total |= flags[i];
    return total;
}
