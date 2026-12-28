#include <stddef.h>

struct node { struct node *next; };

int count_nodes(struct node *head)
{
    struct node *cur;
    int n = 0;
    while (cur != NULL) {
        n++;
        cur = head;
        head = head ? head->next : NULL;
    }
    return n;
}
