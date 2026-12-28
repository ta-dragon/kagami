struct measure { int value; int unit; };

int normalise(int v, int metric)
{
    struct measure m;
    m.value = v;
    if (metric)
        m.unit = 10;
    return m.unit;
}
