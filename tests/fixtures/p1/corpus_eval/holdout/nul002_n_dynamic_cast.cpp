#include <stddef.h>

struct Shape {
    virtual ~Shape() = default;
};
struct Circle : Shape {
    int radius = 1;
};

int radius_of(Shape *s)
{
    auto *c = dynamic_cast<Circle *>(s);
    if (!c)
        return 0;
    return c->radius;
}
