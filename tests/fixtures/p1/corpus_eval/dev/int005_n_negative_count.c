int adjust(int v, int s)
{
    if (s < 0) {
        if (s < -8)
            return 0;
        return (v & 0xFF) << -s;
    }
    if (s > 31)
        return 0;
    return v >> s;
}
