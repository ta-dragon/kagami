#include <stddef.h>

struct node { struct node *next; };

int count_nodes(struct node *head)
{
    struct node *cur;
    int n = 0;
    for (cur = head; cur != NULL; cur = cur->next)
        n++;
    return n;
}
