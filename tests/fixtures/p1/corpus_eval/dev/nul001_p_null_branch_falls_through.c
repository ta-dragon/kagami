#include <stddef.h>

struct req { int len; };
int errors;

int req_length(const struct req *r)
{
    if (r == NULL) {
        errors++;
    }
    return r->len;
}
