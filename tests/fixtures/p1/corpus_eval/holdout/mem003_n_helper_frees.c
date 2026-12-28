#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct job { int status; };

static void job_release_copy(const struct job *j)
{
    struct job *copy = malloc(sizeof *copy);
    if (copy) {
        *copy = *j;
        free(copy);
    }
}

int job_finish(struct job *j)
{
    job_release_copy(j);
    return j->status;
}
