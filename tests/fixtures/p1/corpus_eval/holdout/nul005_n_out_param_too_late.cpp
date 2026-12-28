#include <stddef.h>

static int store = 9;

static void lookup(int **out)
{
    *out = &store;
}

int fetch()
{
    int *hit;
    lookup(&hit);
    if (hit == nullptr)
        return -1;
    return *hit;
}
