struct Meter {
    int rate = 0;
    int ticks = 100;
};

int seconds()
{
    Meter m;
    return m.ticks / m.rate;
}
