#include <stddef.h>

unsigned char *skip_header(unsigned char *pkt, int len)
{
    if (pkt == NULL)
        return NULL;
    if (len > 4)
        pkt += 4;
    return pkt;
}
