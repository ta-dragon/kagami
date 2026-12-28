int second_item(void)
{
    int a = 1;
    int *items[3];
    items[0] = &a;
    return *items[1];
}
