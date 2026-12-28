#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

unsigned char *snapshot(const unsigned char *data, int len)
{
    unsigned char *tmp = malloc(256);
    if (!tmp)
        return NULL;
    for (int i = 0; i < len && i < 256; i++)
        tmp[i] = data[i];
    return tmp;
}
