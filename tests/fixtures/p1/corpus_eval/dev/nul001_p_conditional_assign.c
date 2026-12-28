#include <stddef.h>

static int scratch;

void publish(int want, int value)
{
    int *out = NULL;
    if (want)
        out = &scratch;
    *out = value;
}
