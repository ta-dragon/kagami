int last_of(const int *v, int n)
{
    int last;
    if (n < 1)
        return 0;
    for (int i = 0; i < n; ++i)
        last = v[i];
    return last;
}
