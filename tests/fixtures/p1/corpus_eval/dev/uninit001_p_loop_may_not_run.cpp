int last_of(const int *v, int n)
{
    int last;
    for (int i = 0; i < n; ++i)
        last = v[i];
    return last;
}
