unsigned count_bits(unsigned x)
{
    unsigned n = 0;
    for (int i = 0; i <= 32; i++)
        n += (x >> i) & 1u;
    return n;
}
