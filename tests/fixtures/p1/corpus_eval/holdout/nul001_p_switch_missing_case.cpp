#include <stddef.h>

struct Sink {
    int count = 0;
    void push() { ++count; }
};

void route(int mode, Sink &a, Sink &b)
{
    Sink *target = nullptr;
    switch (mode) {
    case 0:
        target = &a;
        break;
    case 1:
        target = &b;
        break;
    default:
        break;
    }
    target->push();
}
