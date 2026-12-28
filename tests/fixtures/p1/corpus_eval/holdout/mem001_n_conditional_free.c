#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int *retained;

void sample(int keep)
{
    int *v = malloc(sizeof *v);
    if (!v)
        return;
    *v = keep;
    if (keep) {
        free(retained);
        retained = v;
    } else {
        free(v);
    }
}
