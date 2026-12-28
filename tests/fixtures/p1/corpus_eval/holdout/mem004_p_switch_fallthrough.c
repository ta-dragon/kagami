#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void dispatch(int kind, void *msg)
{
    switch (kind) {
    case 1:
        free(msg);
        /* fall through */
    case 2:
        free(msg);
        break;
    default:
        free(msg);
        break;
    }
}
