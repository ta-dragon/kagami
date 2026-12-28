struct Stats {
    int total = 0;
};

int tally(const int *v, int n)
{
    Stats *s = new Stats;
    for (int i = 0; i < n; ++i)
        s->total += v[i] > 0;
    const int result = s->total;
    delete s;
    return result;
}
