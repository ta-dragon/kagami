#include <stddef.h>
_Noreturn void abort(void);
_Noreturn void exit(int);

static int cleanups;

void die_if(int code)
{
    if (code)
        exit(code);
    cleanups++;
}
