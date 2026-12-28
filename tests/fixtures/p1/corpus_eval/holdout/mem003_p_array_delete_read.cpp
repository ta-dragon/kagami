int largest(int n)
{
    int *v = new int[8]{};
    int best = n;
    delete[] v;
    if (v[0] > best)
        best = v[0];
    return best;
}
