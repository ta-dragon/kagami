#include <stddef.h>

static int hits;

void refresh(void)
{
    int *cache = NULL;
    if (cache != NULL) {
        hits += *cache;
    }
    hits++;
}
