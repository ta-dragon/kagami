#include <stddef.h>

int ready(int armed)
{
    int *latch;
    latch = NULL;
    if (armed && latch)
        return 1;
    return 0;
}
