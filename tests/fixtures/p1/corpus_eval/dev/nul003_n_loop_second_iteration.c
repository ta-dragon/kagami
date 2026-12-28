#include <stddef.h>

int sum_until_done(int *p)
{
    int sum = 0;
    for (int i = 0; i < 2; i++) {
        sum += *p;
        if (sum > 0) {
            p = NULL;
            break;
        }
    }
    return sum;
}
