static int verbose_count;

int emit(int n)
{
    constexpr bool kVerbose = false;
    if (kVerbose) {
        verbose_count += n;
    }
    return n;
}
