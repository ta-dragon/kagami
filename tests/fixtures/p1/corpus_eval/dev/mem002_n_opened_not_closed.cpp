#include <stddef.h>
extern "C" {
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
}

FILE *open_for_read(const char *path)
{
    FILE *probe = fopen(path, "r");
    if (probe == nullptr)
        return nullptr;
    return probe;
}
