#include <stddef.h>
size_t strlen(const char *);
char *strcpy(char *, const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int strcmp(const char *, const char *);
char *strchr(const char *, int);
char *strdup(const char *);
char *getenv(const char *);

int greet(void)
{
    static const char text[] = "hello world";
    char word[sizeof text];
    memcpy(word, text, sizeof text);
    return word[0];
}
