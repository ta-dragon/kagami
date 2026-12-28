#include <stddef.h>

int first_byte(const char *buf, int len)
{
    const char *p = len > 0 ? buf : NULL;
    int c = *p;
    return c;
}
