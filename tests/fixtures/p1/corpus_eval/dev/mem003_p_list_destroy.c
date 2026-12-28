#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct node { struct node *next; };

void destroy(struct node *head)
{
    for (struct node *cur = head; cur != NULL;
         cur = cur->next) {
        free(cur);
    }
}
