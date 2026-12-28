#include <stddef.h>
_Noreturn void abort(void);
_Noreturn void exit(int);

static int cleanups;

void die(int code)
{
    exit(code);
    cleanups++;
}
