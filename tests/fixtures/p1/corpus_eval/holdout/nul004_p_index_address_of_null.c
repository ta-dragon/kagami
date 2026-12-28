#include <stddef.h>

struct slot { int used; };

struct slot *slot_addr(int i)
{
    struct slot *table = NULL;
    return &table[i];
}
