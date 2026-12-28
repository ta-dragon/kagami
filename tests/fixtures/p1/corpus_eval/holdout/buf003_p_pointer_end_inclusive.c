int total(void)
{
    int data[5] = {1, 2, 3, 4, 5};
    int *end = data + 5;
    int s = 0;
    for (int *p = data; p <= end; p++)
        s += *p;
    return s;
}
