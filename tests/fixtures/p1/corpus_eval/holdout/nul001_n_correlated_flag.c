#include <stddef.h>

static int cell;

void maybe_store(int enabled, int v)
{
    int *slot = NULL;
    int have = 0;
    if (enabled) {
        slot = &cell;
        have = 1;
    }
    if (have)
        *slot = v;
}
