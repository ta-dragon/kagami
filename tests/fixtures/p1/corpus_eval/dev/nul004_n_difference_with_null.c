#include <stddef.h>

long span(const char *s)
{
    const char *start = s;
    if (!s)
        return 0;
    while (*s)
        s++;
    return (long)(s - start);
}
