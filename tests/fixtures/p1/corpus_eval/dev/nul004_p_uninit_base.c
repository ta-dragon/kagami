#include <stddef.h>

int *end_of(int count)
{
    int *begin;
    int *end = begin + count;
    return end;
}
