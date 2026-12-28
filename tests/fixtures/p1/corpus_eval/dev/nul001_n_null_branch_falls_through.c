#include <stddef.h>
_Noreturn void abort(void);
_Noreturn void exit(int);

struct req { int len; };

int req_length(const struct req *r)
{
    if (r == NULL) {
        abort();
    }
    return r->len;
}
