#include <stddef.h>

static int store = 9;

static void lookup(int **out)
{
    *out = &store;
}

int fetch()
{
    int *hit;
    if (hit == nullptr) {
        lookup(&hit);
    }
    return 0;
}
