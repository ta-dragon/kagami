#include <stddef.h>

void drop(int *&p)
{
    if (p == nullptr)
        return;
    delete p;
    p = nullptr;
}
