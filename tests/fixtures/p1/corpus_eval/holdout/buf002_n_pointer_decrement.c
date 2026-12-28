void in_bounds(void)
{
    char buf[8] = {0};
    char *p = buf + 8;
    p -= 2;
    *p = 'x';
}
