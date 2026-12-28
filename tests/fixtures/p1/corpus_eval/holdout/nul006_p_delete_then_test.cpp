#include <stddef.h>

void drop(int *p)
{
    delete p;
    p = nullptr;
    if (p == nullptr)
        return;
    *p = 0;
}
