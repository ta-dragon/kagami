/* Declarations instead of system headers: the same text on every host. */
typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ssize_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef int pid_t;
typedef struct FILE FILE;
typedef struct regex_t {
  void *state[8];
} regex_t;
#define NULL ((void *)0)
#define bool _Bool
#define true 1
#define false 0
#define EOF (-1)
#define INT_MAX __INT_MAX__
#define INT_MIN (-__INT_MAX__ - 1)
#define UINT_MAX 4294967295u
#define UCHAR_MAX 255
#define UINT8_MAX 255
#define SIZE_MAX __SIZE_MAX__
#define PATH_MAX 4096
#define ERANGE 34
#define EINVAL 22
#define REG_EXTENDED 1
extern int errno;
extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

int printf(const char *, ...);
int fprintf(FILE *, const char *, ...);
int snprintf(char *, size_t, const char *, ...);
int scanf(const char *, ...);
int sscanf(const char *, const char *, ...);
int puts(const char *);
int fputs(const char *, FILE *);
int putchar(int);
char *fgets(char *, int, FILE *);
int fgetc(FILE *);
int getchar(void);
size_t fread(void *, size_t, size_t, FILE *);
FILE *fopen(const char *, const char *);
int fclose(FILE *);
int remove(const char *);
ssize_t getline(char **, size_t *, FILE *);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
ssize_t recv(int, void *, size_t, int);
int unlink(const char *);
unsigned sleep(unsigned);
int execl(const char *, const char *, ...);
int execv(const char *, char *const[]);
void _exit(int);
pid_t fork(void);
pid_t waitpid(pid_t, int *, int);
char *realpath(const char *, char *);
char *basename(char *);

int atoi(const char *);
long atol(const char *);
double atof(const char *);
long strtol(const char *, char **, int);
unsigned long strtoul(const char *, char **, int);
long labs(long);
int rand(void);
char *getenv(const char *);
int system(const char *);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);

size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strstr(const char *, const char *);
char *strpbrk(const char *, const char *);
size_t strspn(const char *, const char *);
size_t strcspn(const char *, const char *);
char *strcpy(char *, const char *);
char *strncat(char *, const char *, size_t);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int isalnum(int);
int isdigit(int);

int regcomp(regex_t *, const char *, int);
int regexec(const regex_t *, const char *, size_t, void *, int);
void regfree(regex_t *);
