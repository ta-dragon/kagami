#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int load(int bad)
{
    char *buf = malloc(64);
    int rc = 0;
    if (!buf)
        return -1;
    if (bad) {
        free(buf);
        rc = -2;
        goto out;
    }
    buf[0] = 1;
out:
    free(buf);
    return rc;
}
