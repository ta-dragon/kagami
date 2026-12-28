#include <stddef.h>

struct session { char *buf; int used; };

void reset_session(struct session *s)
{
    s->used = 0;
    s->buf = NULL;
    s->buf[0] = '\0';
}
