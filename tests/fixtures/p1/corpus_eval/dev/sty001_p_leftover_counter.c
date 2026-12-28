int length(const char *s)
{
    int count;
    const char *p = s;
    while (*p)
        p++;
    return (int)(p - s);
}
