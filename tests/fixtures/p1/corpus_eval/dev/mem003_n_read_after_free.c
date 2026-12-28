#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct node { int value; };

int pop_value(struct node *n)
{
    int v = n->value;
    free(n);
    return v;
}
