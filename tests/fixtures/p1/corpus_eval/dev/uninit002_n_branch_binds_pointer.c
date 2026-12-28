static int primary;
static int secondary;

int read_primary(int use)
{
    int *src;
    if (use)
        src = &primary;
    else
        src = &secondary;
    return *src;
}
