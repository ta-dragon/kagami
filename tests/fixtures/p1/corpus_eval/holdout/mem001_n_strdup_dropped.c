#include <stddef.h>
size_t strlen(const char *);
char *strcpy(char *, const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int strcmp(const char *, const char *);
char *strchr(const char *, int);
char *strdup(const char *);
char *getenv(const char *);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

int starts_with_slash(const char *path)
{
    char *dup = strdup(path);
    if (dup == NULL)
        return 0;
    int r = dup[0] == '/';
    free(dup);
    return r;
}
