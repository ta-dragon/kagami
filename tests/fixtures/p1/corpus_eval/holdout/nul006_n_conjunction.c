#include <stddef.h>

static int flag;

int ready(int armed)
{
    int *latch;
    latch = NULL;
    if (armed)
        latch = &flag;
    if (armed && latch)
        return 1;
    return 0;
}
