#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

void consume(char *line, int verbose)
{
    if (verbose) {
        free(line);
        return;
    }
    free(line);
}
