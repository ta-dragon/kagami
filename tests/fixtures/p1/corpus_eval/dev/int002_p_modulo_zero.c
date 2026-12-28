int wrap(int pos, int size)
{
    if (size != 0)
        return pos;
    return pos % size;
}
