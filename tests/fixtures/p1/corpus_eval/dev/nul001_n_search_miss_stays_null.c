#include <stddef.h>

struct item { int id; int price; };

int price_of(struct item *items, int n, int id)
{
    struct item *hit = NULL;
    int i;
    for (i = 0; i < n; i++) {
        if (items[i].id == id) {
            hit = &items[i];
            break;
        }
    }
    if (!hit)
        return -1;
    return hit->price;
}
