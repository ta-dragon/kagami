struct pixel { unsigned char r; };

struct pixel brighten(void)
{
    struct pixel p;
    int base = 250;
    p.r = base + base;
    return p;
}
