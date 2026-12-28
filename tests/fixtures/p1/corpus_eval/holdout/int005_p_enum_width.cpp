enum Field { kLow = 0, kHigh = 48 };

int extract(int packed)
{
    Field f = kHigh;
    return packed >> f;
}
