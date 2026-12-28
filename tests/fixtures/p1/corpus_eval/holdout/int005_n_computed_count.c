unsigned top_byte(unsigned v)
{
    int index = 5;
    return v >> ((index * 8) & 31);
}
