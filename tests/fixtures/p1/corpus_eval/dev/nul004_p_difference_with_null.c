#include <stddef.h>

long span(const char *s)
{
    const char *start = NULL;
    return (long)(s - start);
}
