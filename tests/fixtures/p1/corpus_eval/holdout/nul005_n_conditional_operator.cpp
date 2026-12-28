#include <stddef.h>

int probe(int *source)
{
    int *cached{};
    int state = cached != nullptr ? 1 : 0;
    cached = source;
    return state + (cached ? 1 : 0);
}
