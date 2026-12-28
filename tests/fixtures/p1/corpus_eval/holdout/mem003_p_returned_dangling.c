#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

char *scratch_name(void)
{
    char *s = malloc(8);
    if (!s)
        return NULL;
    s[0] = '\0';
    free(s);
    return s;
}
