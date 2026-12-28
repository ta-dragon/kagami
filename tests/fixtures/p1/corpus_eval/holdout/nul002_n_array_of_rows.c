#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int **make_grid(int rows)
{
    int **g = calloc((size_t)rows, sizeof *g);
    if (!g)
        return NULL;
    for (int i = 0; i < rows; i++) {
        g[i] = malloc(8 * sizeof **g);
        if (g[i] == NULL) {
            while (i > 0)
                free(g[--i]);
            free(g);
            return NULL;
        }
        g[i][0] = i;
    }
    return g;
}
