int shrink(int value, int d)
{
    if (d) {
        return value;
    }
    value /= d;
    return value;
}
