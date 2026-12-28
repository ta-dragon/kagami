bool fits(unsigned long long used, unsigned long long cap)
{
    unsigned long long left = cap - used;
    if (left < 0)
        return false;
    return left > 4;
}
