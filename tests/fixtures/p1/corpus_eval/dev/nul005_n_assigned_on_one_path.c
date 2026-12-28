#include <stddef.h>

static int a_value = 1;

int selected(int pick)
{
    int *sel = NULL;
    if (pick)
        sel = &a_value;
    if (sel != NULL)
        return *sel;
    return 0;
}
