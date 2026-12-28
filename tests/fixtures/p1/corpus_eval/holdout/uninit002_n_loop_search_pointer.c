#include <stddef.h>

int best_positive(int *v, int n)
{
    int *best = NULL;
    int i;
    for (i = 0; i < n; i++) {
        if (v[i] > 0) {
            best = &v[i];
            break;
        }
    }
    return best ? *best : 0;
}
