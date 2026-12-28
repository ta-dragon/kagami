#include <stddef.h>

struct cache { char *line; int misses; };

void invalidate(struct cache *c)
{
    c->line = NULL;
    if (c->line == NULL)
        c->misses++;
}
