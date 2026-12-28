#include <stddef.h>

int init_local(int *p)
{
    if (p == NULL)
        return -1;
    return *p;
}
