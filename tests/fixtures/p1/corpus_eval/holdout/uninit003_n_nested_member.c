#include <stddef.h>
size_t strlen(const char *);
char *strcpy(char *, const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int strcmp(const char *, const char *);
char *strchr(const char *, int);
char *strdup(const char *);
char *getenv(const char *);

struct pt { int x; int y; };
struct rect { struct pt lo; struct pt hi; };

int top(void)
{
    struct rect r;
    memset(&r, 0, sizeof r);
    r.hi.x = 5;
    return r.hi.y;
}
