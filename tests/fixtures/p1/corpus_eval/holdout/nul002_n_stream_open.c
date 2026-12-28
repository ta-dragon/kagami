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

int first_char(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return -1;
    int c = fgetc(f);
    fclose(f);
    return c;
}
