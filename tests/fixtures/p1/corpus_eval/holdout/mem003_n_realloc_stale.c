#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int extend(int *data)
{
    int *grown = realloc(data, 64 * sizeof *data);
    if (!grown) {
        int first = data[0];
        free(data);
        return first;
    }
    int first = grown[0];
    free(grown);
    return first;
}
