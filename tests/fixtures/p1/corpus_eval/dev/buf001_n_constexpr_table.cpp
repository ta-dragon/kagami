constexpr int kNarrow = 4;

int narrow_sum()
{
    int narrow[kNarrow] = {};
    int s = 0;
    for (int i = 0; i < kNarrow; ++i)
        s += narrow[i];
    return s;
}
