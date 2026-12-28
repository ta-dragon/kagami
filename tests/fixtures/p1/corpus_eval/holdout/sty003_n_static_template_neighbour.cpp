static int prepare(int v)
{
    return v & 7;
}

template <typename T>
int drive(T v)
{
    return prepare(static_cast<int>(v));
}

int go(long v)
{
    return drive(v);
}
