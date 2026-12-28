#include <stddef.h>

static int scratch;
static int spare;

void publish(int want, int value)
{
    int *out = NULL;
    if (want)
        out = &scratch;
    else
        out = &spare;
    *out = value;
}
