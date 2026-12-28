int fill_report(void)
{
    char line[10];
    for (int i = 0; i < (int)(sizeof line / sizeof line[0]); i++)
        line[i] = '-';
    return line[0];
}
