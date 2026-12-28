bool fits(unsigned long long used, unsigned long long cap)
{
    if (cap < used)
        return false;
    return cap - used > 4;
}
