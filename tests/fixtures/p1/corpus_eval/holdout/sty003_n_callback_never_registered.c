void sort_ints(int *v, int n, int (*cmp)(int, int));

static int ascending(int a, int b)
{
    return (a > b) - (a < b);
}

static int descending(int a, int b)
{
    return (a < b) - (a > b);
}

void order(int *v, int n, int reverse)
{
    sort_ints(v, n, reverse ? descending : ascending);
}
