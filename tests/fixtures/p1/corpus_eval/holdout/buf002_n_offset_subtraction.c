static int hist[16];

int lagged(int i)
{
    if (i < 0 || i >= 16)
        return 0;
    if (i >= 4)
        return hist[i - 4];
    return hist[i];
}
