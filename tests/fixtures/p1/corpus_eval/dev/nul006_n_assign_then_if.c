#include <stddef.h>

static int hits;
static int entry;

void refresh(int warm)
{
    int *cache = NULL;
    if (warm)
        cache = &entry;
    if (cache != NULL) {
        hits += *cache;
    }
    hits++;
}
