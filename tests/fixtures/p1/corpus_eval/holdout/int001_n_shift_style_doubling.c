unsigned capacity(void)
{
    unsigned cap = 1u;
    for (int i = 0; i < 30; i++)
        cap *= 2u;
    return cap;
}
