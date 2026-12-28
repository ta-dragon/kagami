#include <stddef.h>

int init_local(void)
{
    int value = 0;
    int *p = &value;
    if (p == NULL)
        return -1;
    return *p;
}
