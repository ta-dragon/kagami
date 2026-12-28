signed char encode_len(int len)
{
    if (len >= -128 && len <= 127)
        return (signed char)len;
    return 0;
}
