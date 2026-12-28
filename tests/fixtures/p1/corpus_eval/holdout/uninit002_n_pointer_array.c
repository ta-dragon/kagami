int second_item(void)
{
    int a = 1;
    int b = 2;
    int *items[3];
    items[0] = &a;
    items[1] = &b;
    return *items[1];
}
