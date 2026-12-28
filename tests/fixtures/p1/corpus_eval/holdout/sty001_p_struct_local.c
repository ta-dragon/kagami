struct timer { int start; int stop; };

int duration(const struct timer *t)
{
    struct timer snapshot;
    if (t->stop < t->start || t->start < 0)
        return 0;
    return t->stop - t->start;
}
