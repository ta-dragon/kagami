struct measure { int value; int unit; };

int normalise(int v, int metric)
{
    struct measure m = { v, 1 };
    if (metric)
        m.unit = 10;
    return m.unit + (m.value != 0);
}
