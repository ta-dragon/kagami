static int weights[5];

static int index_of(int key)
{
    for (int i = 0; i < 5; i++)
        if (weights[i] == key)
            return i;
    return -1;
}

void bump(int key)
{
    int i = index_of(key);
    if (i < 0)
        weights[i] = key;
}
