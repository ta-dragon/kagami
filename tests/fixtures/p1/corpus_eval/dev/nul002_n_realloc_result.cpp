#include <stddef.h>
extern "C" {
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
}

struct Buffer {
    char *data;
    size_t size;
};

bool grow(Buffer &b)
{
    char *next = static_cast<char *>(realloc(b.data, b.size * 2));
    if (next == nullptr)
        return false;
    next[b.size] = '\0';
    b.data = next;
    b.size *= 2;
    return true;
}
