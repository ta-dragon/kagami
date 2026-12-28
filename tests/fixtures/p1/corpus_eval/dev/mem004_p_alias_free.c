#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void shared(void)
{
    char *owner = malloc(10);
    char *borrow = owner;
    if (!owner)
        return;
    free(borrow);
    free(owner);
}
