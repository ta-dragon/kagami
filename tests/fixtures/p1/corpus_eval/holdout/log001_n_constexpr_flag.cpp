static int verbose_count;

int emit(int n, bool verbose)
{
    if (verbose) {
        verbose_count = n;
    }
    return n + verbose_count;
}
