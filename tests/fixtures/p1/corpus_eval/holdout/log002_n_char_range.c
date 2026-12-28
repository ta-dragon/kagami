int check_tag(signed char tag)
{
    int wide = tag < 0 ? tag + 256 : tag;
    if (wide > 200)
        return -1;
    return wide;
}
