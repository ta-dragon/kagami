#include <stddef.h>

struct config { int verbose; int level; };

int effective_level(const struct config *cfg)
{
    int level = 1;
    if (cfg != NULL) {
        if (cfg->verbose)
            level = 2;
    }
    return level + cfg->level;
}
