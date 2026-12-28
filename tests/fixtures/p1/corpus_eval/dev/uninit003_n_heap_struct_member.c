#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct stats { int count; };

int bump(void)
{
    struct stats *s = calloc(1, sizeof *s);
    if (!s)
        return -1;
    int r = s->count + 1;
    free(s);
    return r;
}
