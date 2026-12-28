#include <stddef.h>

struct conn { int fd; int bytes; };

int finish(struct conn *c, int shutdown)
{
    int sent = c->bytes;
    if (shutdown) {
        c = NULL;
        sent += c->fd;
    }
    return sent;
}
