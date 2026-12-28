int mean_positive(const int *v, int len)
{
    int sum = 0;
    int n = 0;
    for (int i = 0; i < len; i++) {
        if (v[i] > 0 && v[i] < 1000 && sum < 1000000) {
            sum += v[i];
            n++;
        }
    }
    return n ? sum / n : 0;
}
