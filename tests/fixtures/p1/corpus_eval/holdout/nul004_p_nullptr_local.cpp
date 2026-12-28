#include <stddef.h>

int *previous(bool keep, int *p)
{
    int *q = keep ? p : nullptr;
    if (!keep)
        --q;
    return q;
}
