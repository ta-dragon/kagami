static int parse_digit(char c, int *out)
{
    if (c < '0' || c > '9')
        return 0;
    *out = c - '0';
    return 1;
}

int digit_value(char c)
{
    int d;
    if (!parse_digit(c, &d))
        return -1;
    return d;
}
