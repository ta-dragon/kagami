#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

size_t strlen(const char *);

int report(char *msg, int failed)
{
    if (failed) {
        free(msg);
        return -1;
    }
    return (int)strlen(msg);
}
