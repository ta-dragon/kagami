void swap_values(int &a, int &b)
{
    int tmp = a;
    a = b;
    b = b;
    static int last;
    last = tmp;
}
