int scale(int x)
{
    if (x > 1000 || x < -1000)
        return x;
    return x * 100000;
}
