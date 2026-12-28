struct vec2 { int x; int y; };

int make_y(int x)
{
    struct vec2 v;
    v.x = x;
    v.y = 1;
    return v.y + v.x;
}
