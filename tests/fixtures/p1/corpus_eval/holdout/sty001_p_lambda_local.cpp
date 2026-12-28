int apply(int x)
{
    auto step = [](int v) {
        int offset = 4;
        return v & 0xFF;
    };
    return step(x);
}
