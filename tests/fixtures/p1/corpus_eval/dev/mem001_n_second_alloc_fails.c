#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct pair { int *keys; int *vals; };

int pair_init(struct pair *p)
{
    int *keys = malloc(16 * sizeof *keys);
    int *vals = malloc(16 * sizeof *vals);
    if (!keys || !vals) {
        free(keys);
        free(vals);
        return -1;
    }
    p->keys = keys;
    p->vals = vals;
    return 0;
}
