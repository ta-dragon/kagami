#include <stddef.h>

struct cache { char *line; int misses; };
void reload(struct cache *c);

void invalidate(struct cache *c)
{
    c->line = NULL;
    reload(c);
    if (c->line == NULL)
        c->misses++;
}
