struct point { int x; int y; };

int origin_x(void)
{
    struct point o = {0, 0};
    struct point *pt = &o;
    return pt->x;
}
