void shift_in(int v)
{
    int q[8] = {0};
    for (int i = 7; i > 0; i--)
        q[i] = q[i - 1];
    q[0] = v;
}
