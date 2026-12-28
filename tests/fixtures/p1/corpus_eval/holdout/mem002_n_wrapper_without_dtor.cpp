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

class Journal {
public:
    explicit Journal(const char *path) : file_(fopen(path, "a")) {}
    ~Journal()
    {
        if (file_)
            fclose(file_);
    }
    Journal(const Journal &) = delete;
    Journal &operator=(const Journal &) = delete;
    void note(const char *text)
    {
        if (file_)
            fputs(text, file_);
    }

private:
    FILE *file_;
};

void record(const char *path)
{
    Journal j(path);
    j.note("start");
}
