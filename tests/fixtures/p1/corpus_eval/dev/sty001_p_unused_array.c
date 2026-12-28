int twice(int x)
{
    char scratch[128];
    int y = x & 0xFFFF;
    return y + y;
}
