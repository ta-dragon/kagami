static int table[32];

int lookup(int i)
{
    if (i < 0 || i >= 32)
        return -1;
    return table[i];
}
