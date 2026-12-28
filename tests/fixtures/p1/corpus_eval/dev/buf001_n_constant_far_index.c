int reading(int base)
{
    int samples[8] = {0};
    samples[0] = base;
    samples[7] = base;
    return samples[0] + samples[7];
}
