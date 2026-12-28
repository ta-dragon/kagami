int clamp(int v)
{
    if (v > 100)
        v = 100;
    else if (v < 0)
        v = 0;
    return v;
}
