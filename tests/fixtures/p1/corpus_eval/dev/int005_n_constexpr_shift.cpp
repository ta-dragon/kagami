template <int N>
unsigned bit()
{
    if constexpr (N < 32)
        return 1u << N;
    else
        return 0u;
}

unsigned high_flag()
{
    return bit<35>();
}
