int flag_for(int n)
{
    if (n >= 0 && n < 31)
        return 1 << n;
    return 0;
}
