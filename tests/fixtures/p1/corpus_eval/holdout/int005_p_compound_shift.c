unsigned long long clear_word(unsigned long long w)
{
    int width = 64;
    w <<= width;
    return w;
}
