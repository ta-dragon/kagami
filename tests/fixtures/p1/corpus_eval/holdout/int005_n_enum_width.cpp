enum Field { kLow = 0, kHigh = 48 };

long long extract(long long packed)
{
    Field f = kHigh;
    return packed >> f;
}
