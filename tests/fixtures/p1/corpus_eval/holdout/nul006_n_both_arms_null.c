#include <stddef.h>

int choose(int mode)
{
    const char *label;
    if (mode)
        label = "on";
    else
        label = NULL;
    if (label == NULL)
        return 0;
    return 1;
}
