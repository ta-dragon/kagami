#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void process(const int *items, int n)
{
    for (int i = 0; i < n; i++) {
        int *work = malloc(sizeof *work);
        if (!work)
            break;
        *work = items[i];
        if (*work < 0) {
            free(work);
            continue;
        }
        free(work);
    }
}
