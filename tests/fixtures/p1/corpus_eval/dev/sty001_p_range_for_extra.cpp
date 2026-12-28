int count_even()
{
    int values[4] = {1, 2, 3, 4};
    int skipped;
    int n = 0;
    for (int v : values)
        n += v % 2 == 0;
    return n;
}
