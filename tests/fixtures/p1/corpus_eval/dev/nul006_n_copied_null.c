#include <stddef.h>

int open_slot(int id, void *existing)
{
    void *handle = existing;
    if (!handle)
        return id;
    return -1;
}
