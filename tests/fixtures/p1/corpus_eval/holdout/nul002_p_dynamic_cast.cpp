#include <stddef.h>

struct Shape {
    virtual ~Shape() = default;
};
struct Circle : Shape {
    int radius = 1;
};

int radius_of(Shape *s)
{
    Circle *c = dynamic_cast<Circle *>(s);
    return c->radius;
}
