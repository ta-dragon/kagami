void compact(int *v, int n)
{
    int out = 0;
    for (int i = 0; i < n; i++)
        if (v[i] != 0)
            v[out++] = v[i];
}
