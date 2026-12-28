struct pt { int x; int y; };
struct rect { struct pt lo; struct pt hi; };

int top(void)
{
    struct rect r;
    r.lo.x = 0;
    r.lo.y = 0;
    r.hi.x = 5;
    return r.hi.y;
}
