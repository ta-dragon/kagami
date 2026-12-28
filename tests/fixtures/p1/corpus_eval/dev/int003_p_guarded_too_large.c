signed char encode_len(int len)
{
    if (len > 1000)
        return (signed char)len;
    return 0;
}
