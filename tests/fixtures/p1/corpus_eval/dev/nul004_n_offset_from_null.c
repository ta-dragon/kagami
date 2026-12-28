#include <stddef.h>

static char storage[64];

char *cursor_at(int off)
{
    char *base = storage;
    if (off < 0 || off >= 64)
        return NULL;
    return base + off;
}
