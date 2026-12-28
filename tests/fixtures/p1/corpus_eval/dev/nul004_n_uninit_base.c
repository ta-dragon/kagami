#include <stddef.h>

int *end_of(int *data, int count)
{
    int *begin;
    begin = data;
    if (!begin)
        return NULL;
    int *end = begin + count;
    return end;
}
