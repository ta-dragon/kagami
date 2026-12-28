int squares(void)
{
    int sq[10];
    for (int i = 1; i <= 10; i++)
        sq[i - 1] = i;
    return sq[3];
}
