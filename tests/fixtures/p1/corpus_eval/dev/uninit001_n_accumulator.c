int max_of(const int *v, int n)
{
    int best;
    if (n <= 0)
        return 0;
    best = v[0];
    for (int i = 1; i < n; i++)
        if (v[i] > best)
            best = v[i];
    return best;
}
