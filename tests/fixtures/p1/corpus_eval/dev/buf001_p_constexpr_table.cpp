constexpr int kNarrow = 4;
constexpr int kWide = 12;

int narrow_sum()
{
    int narrow[kNarrow] = {};
    int s = 0;
    for (int i = 0; i < kWide; ++i)
        s += narrow[i];
    return s;
}
