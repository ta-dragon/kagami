long long day_micros(void)
{
    int seconds = 86400;
    int per_second = 1000000;
    long long total = (long long)seconds * per_second;
    return total;
}
