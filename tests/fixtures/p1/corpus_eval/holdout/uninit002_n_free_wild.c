#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int cleanup(int allocate)
{
    char *tmp = NULL;
    if (allocate) {
        tmp = malloc(8);
        if (!tmp)
            return -1;
    }
    free(tmp);
    return 0;
}
