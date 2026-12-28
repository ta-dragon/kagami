struct pixel { unsigned char r; };

struct pixel brighten(int base)
{
    struct pixel p;
    int sum = base < 128 && base >= 0 ? base + base : 255;
    p.r = (unsigned char)sum;
    return p;
}
