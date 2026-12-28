namespace {
int low(int v)
{
    return v & 1;
}
int high(int v)
{
    return v >> 1;
}
} // namespace

int run(int v)
{
    return low(v) | high(v);
}
