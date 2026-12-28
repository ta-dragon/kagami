#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int churn(int n)
{
    int made = 0;
    for (int i = 0; i < n; i++) {
        char *chunk = malloc(32);
        if (chunk)
            made++;
        free(chunk);
    }
    return made;
}
