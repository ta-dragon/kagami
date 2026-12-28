#include <stddef.h>

unsigned char *skip_header(unsigned char *pkt, int len)
{
    if (pkt == NULL) {
        pkt += 4;
        return pkt;
    }
    return len > 4 ? pkt + 4 : pkt;
}
