template <int N>
int zero(int (&a)[N])
{
    int n = 0;
    for (int i = 0; i <= N; ++i) {
        a[i] = 0;
        ++n;
    }
    return n;
}

int clear_six()
{
    int a[6];
    return zero(a);
}
