#include <stddef.h>

static char fixed[16];

char *get_buffer(void)
{
    char *buf;
    if (buf == NULL)
        buf = fixed;
    return buf;
}
