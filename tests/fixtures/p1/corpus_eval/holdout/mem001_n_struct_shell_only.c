#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct vec { int *data; int len; };

int vec_probe(int len)
{
    struct vec *v = malloc(sizeof *v);
    if (!v)
        return -1;
    v->len = len;
    v->data = calloc(8, sizeof *v->data);
    int ok = v->data != NULL;
    free(v->data);
    free(v);
    return ok;
}
