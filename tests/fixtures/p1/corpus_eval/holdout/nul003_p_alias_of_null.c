#include <stddef.h>

int alias_read(void)
{
    int *p = NULL;
    int *q = p;
    return *q;
}
