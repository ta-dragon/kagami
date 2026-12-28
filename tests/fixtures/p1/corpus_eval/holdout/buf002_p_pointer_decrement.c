void underrun(void)
{
    char buf[8] = {0};
    char *p = buf;
    p -= 2;
    *p = 'x';
}
