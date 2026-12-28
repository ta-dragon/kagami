void shift_in(int v)
{
    int q[8] = {0};
    int i = 8;
    while (--i > 0)
        q[i] = q[i - 1];
    q[0] = v;
}
