#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int checksum(const unsigned char *data, int len)
{
    unsigned char *tmp = malloc(256);
    int sum = 0;
    if (!tmp)
        return -1;
    for (int i = 0; i < len && i < 256; i++) {
        tmp[i] = data[i];
        sum ^= tmp[i];
    }
    return sum;
}
