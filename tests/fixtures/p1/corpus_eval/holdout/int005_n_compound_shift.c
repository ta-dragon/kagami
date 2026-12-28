unsigned long long clear_word(unsigned long long w)
{
    for (int done = 0; done < 64; done += 8)
        w <<= 8;
    return w;
}
