#include <stddef.h>

struct row { int n; };

struct row *next_row(struct row *first, int have)
{
    struct row *it = NULL;
    if (have)
        it = first;
    it++;
    return it;
}
