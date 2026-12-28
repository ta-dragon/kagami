struct Meter {
    explicit Meter(int r) : rate(r != 0 ? r : 1) {}
    int rate;
    int ticks = 100;
};

int seconds()
{
    Meter m(0);
    return m.ticks / m.rate;
}
