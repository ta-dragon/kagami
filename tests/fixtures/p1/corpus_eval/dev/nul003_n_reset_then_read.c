#include <stddef.h>

static int slots[4];

int drain(void)
{
    int *cursor = slots;
    int total = *cursor;
    cursor = NULL;
    cursor = &slots[1];
    total += *cursor;
    return total;
}
