int capacity(void)
{
    int cap = 1;
    for (int i = 0; i < 31; i++)
        cap *= 2;
    return cap;
}
