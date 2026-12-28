template <int N>
unsigned bit()
{
    unsigned one = 1;
    int n = N;
    return one << n;
}

unsigned high_flag()
{
    return bit<35>();
}
