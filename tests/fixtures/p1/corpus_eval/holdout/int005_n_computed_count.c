unsigned top_byte(unsigned v)
{
    int index = 3;
    return v >> (index * 8);
}
