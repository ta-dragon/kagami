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
    FILE *in = fopen(from, "rb");
    if (!in)
        return -1;
    FILE *out = fopen(to, "wb");
    if (!out)
        return -2;
    int c;
    while ((c = fgetc(in)) >= 0) {
        char text[2] = {(char)c, 0};
        fputs(text, out);
    }
    fclose(out);
    fclose(in);
    return 0;
}
