#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct item { int ready; };

int prepare(int fail)
{
    struct item *item = malloc(sizeof *item);
    int ok = 0;
    if (!item)
        return -1;
    item->ready = 1;
    if (fail) {
        free(item);
        item = NULL;
        goto done;
    }
    ok = item->ready;
done:
    free(item);
    return ok;
}
