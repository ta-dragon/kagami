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

int duplicate(const char *from, const char *to)
{
    int rc = -1;
    FILE *in = fopen(from, "rb");
    if (!in)
        return rc;
    FILE *out = fopen(to, "wb");
    if (!out)
        goto close_in;
    rc = 0;
    fclose(out);
close_in:
    fclose(in);
    return rc;
}
