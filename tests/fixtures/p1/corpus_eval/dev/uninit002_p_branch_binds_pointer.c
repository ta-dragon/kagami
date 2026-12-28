static int primary;

int read_primary(int use)
{
    int *src;
    if (use)
        src = &primary;
    return *src;
}
