int length(const char *s)
{
    int count = 0;
    while (s[count])
        count++;
    return count;
}
