int best_positive(int *v, int n)
{
    int *best;
    for (int i = 0; i < n; i++) {
        if (v[i] > 0) {
            best = &v[i];
            break;
        }
    }
    return *best;
}
