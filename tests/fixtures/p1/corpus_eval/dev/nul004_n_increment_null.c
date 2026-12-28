#include <stddef.h>

struct row { int n; };

struct row *next_row(struct row *first, int have)
{
    struct row *it = NULL;
    if (have)
        it = first;
    if (it == NULL)
        return NULL;
    it++;
    return it;
}
