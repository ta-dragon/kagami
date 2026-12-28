#include <stddef.h>

struct session { char *buf; int used; };

void reset_session(struct session *s, char *fresh)
{
    s->used = 0;
    s->buf = NULL;
    if (fresh) {
        s->buf = fresh;
        s->buf[0] = '\0';
    }
}
