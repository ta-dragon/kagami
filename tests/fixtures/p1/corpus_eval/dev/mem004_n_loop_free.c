#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void flush(char *pending, int n)
{
    for (int i = 0; i < n; i++) {
        free(pending);
        pending = NULL;
    }
}
