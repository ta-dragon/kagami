void chop_newline(void)
{
    char s[8] = "";
    int n = 0;
    while (s[n] != '\0')
        n++;
    if (n > 0 && s[n - 1] == '\n')
        s[n - 1] = '\0';
}
