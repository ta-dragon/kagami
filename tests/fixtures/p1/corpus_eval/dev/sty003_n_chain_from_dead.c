static int inner(int v)
{
    return v ^ 3;
}

static int outer(int v)
{
    return inner(v);
}

int live(int v)
{
    return outer(v);
}
