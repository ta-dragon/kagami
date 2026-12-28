#include <stddef.h>
typedef struct _iobuf FILE;
FILE *fopen(const char *, const char *);
int fclose(FILE *);
char *fgets(char *, int, FILE *);
int fgetc(FILE *);
int fputs(const char *, FILE *);
size_t fread(void *, size_t, size_t, FILE *);
int open(const char *, int, ...);
int close(int);
long long read(int, void *, size_t);

int read_magic(const char *path)
{
    char magic[4];
    int fd = open(path, 0);
    if (fd < 0)
        return -1;
    long long got = read(fd, magic, sizeof magic);
    close(fd);
    if (got != 4)
        return -2;
    return magic[0];
}
