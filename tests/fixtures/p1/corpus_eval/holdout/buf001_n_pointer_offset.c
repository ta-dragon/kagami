int window(void)
{
    int ring[8] = {0};
    int *p = ring + 6;
    int s = 0;
    for (int *q = p; q < ring + 8; ++q)
        s += *q;
    return s;
}
