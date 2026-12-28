#include <stddef.h>

struct Holder {
    int *payload = nullptr;
};

int transfer(Holder &from, Holder &to)
{
    to.payload = from.payload;
    from.payload = nullptr;
    return *from.payload;
}
