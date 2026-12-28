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

int heads(const char *a, const char *b)
{
    FILE *f = fopen(a, "r");
    if (!f)
        return -1;
    int x = fgetc(f);
    fclose(f);
    f = fopen(b, "r");
    if (!f)
        return -1;
    int y = fgetc(f);
    fclose(f);
    return x == y;
}
