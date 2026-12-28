unsigned mask_low(int bits)
{
    if (bits <= 0)
        return 0u;
    if (bits >= 32)
        return 0xFFFFFFFFu;
    return (1u << bits) - 1u;
}
