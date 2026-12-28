static int table[32];

int lookup(int i)
{
    if (i < 0 || i >= 100)
        return -1;
    return table[i];
}
