struct timer { int start; int stop; };

int duration(const struct timer *t)
{
    struct timer snapshot = *t;
    if (snapshot.stop < snapshot.start || snapshot.start < 0)
        return 0;
    return snapshot.stop - snapshot.start;
}
