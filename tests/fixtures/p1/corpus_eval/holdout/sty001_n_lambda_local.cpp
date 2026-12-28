int apply(int x)
{
    int offset = 4;
    auto step = [offset](int v) {
        return (v & 0xFF) + offset;
    };
    return step(x);
}
