#include <stddef.h>
extern "C" {
size_t strlen(const char *);
char *strcpy(char *, const char *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int strcmp(const char *, const char *);
char *strchr(const char *, int);
char *strdup(const char *);
char *getenv(const char *);
}

struct Packet {
    char header[16];
    int length;
};

void stamp(Packet &p)
{
    static const char zeros[64] = {};
    memcpy(p.header, zeros, sizeof p.header);
    p.length = 0;
}
