int sum_back(void)
{
    int v[6] = {0};
    int s = 0;
    for (int i = 5; i >= -1; i--)
        s += v[i];
    return s;
}
