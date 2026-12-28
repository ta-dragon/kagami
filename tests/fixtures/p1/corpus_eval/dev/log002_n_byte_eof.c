int next_byte(void);

int read_one(void)
{
    int c = next_byte();
    if (c == -1)
        return 0;
    return c;
}
