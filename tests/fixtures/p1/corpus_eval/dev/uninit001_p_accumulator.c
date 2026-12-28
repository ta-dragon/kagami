int sum(const int *v, int n)
{
    int sum;
    for (int i = 0; i < n; i++)
        sum += v[i] & 0xF;
    return n > 0 ? sum : 0;
}
