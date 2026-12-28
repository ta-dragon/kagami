#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

struct job { int status; };

static void job_release(struct job *j)
{
    free(j);
}

int job_finish(struct job *j)
{
    job_release(j);
    return j->status;
}
