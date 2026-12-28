#include <stddef.h>

int sum_twice(int *p)
{
    int sum = 0;
    for (int i = 0; i < 2; i++) {
        sum += *p;
        p = NULL;
    }
    return sum;
}
