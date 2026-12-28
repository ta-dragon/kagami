int next_byte(void);

int read_one(void)
{
    unsigned char c = (unsigned char)next_byte();
    if (c == -1)
        return 0;
    return c;
}
