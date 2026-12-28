#include <stddef.h>

struct slot { int used; };
static struct slot slots[8];

struct slot *slot_addr(int i)
{
    struct slot *table = slots;
    if (i < 0 || i > 7)
        return NULL;
    return &table[i];
}
