#include <stddef.h>

struct node { int weight; struct node *next; };

int is_heavy(const struct node *node)
{
    if (node != NULL && node->weight > 10) {
        if (node->next == NULL)
            return 2;
        return 1;
    }
    return 0;
}
