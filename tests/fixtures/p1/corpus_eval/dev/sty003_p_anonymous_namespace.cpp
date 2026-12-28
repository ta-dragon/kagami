namespace {
int legacy(int v)
{
    return v + 0;
}
int current(int v)
{
    return v & 1;
}
} // namespace

int run(int v)
{
    return current(v);
}
