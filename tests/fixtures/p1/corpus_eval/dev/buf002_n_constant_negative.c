int before_start(void)
{
    int v[4] = {1, 2, 3, 4};
    int *mid = v + 2;
    return mid[-1];
}
