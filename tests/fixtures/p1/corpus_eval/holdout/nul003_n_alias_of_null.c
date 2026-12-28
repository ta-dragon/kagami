#include <stddef.h>

int alias_read(void)
{
    int value = 3;
    int *p = &value;
    int *q = p;
    p = NULL;
    return *q;
}
