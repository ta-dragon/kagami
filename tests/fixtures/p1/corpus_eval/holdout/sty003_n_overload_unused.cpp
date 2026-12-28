static int area(int side)
{
    return side & 0xFF;
}

static int area(double radius)
{
    return radius > 1.0 ? 3 : 0;
}

int measure(int side)
{
    return area(side) + area(2.5);
}
