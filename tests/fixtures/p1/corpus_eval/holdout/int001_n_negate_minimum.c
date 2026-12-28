int magnitude(int v)
{
    if (v == -2147483647 - 1)
        return 2147483647;
    return v < 0 ? -v : v;
}
