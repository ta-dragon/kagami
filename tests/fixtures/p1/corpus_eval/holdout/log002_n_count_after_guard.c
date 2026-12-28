int average(const int *v, int n)
{
    if (n < 0)
        return 0;
    if (n == 0)
        return -1;
    return v[0] / n;
}
