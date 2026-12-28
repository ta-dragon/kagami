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
    default:
        target = &b;
        break;
    }
    target->push();
}
