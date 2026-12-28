static int depth(int n)
{
    return n <= 0 ? 0 : 1 + depth(n - 1);
}

int root(void)
{
    return depth(3);
}
