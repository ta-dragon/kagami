int read_ref(const int &value)
{
    const int *p = &value;
    if (p == nullptr)
        return -1;
    return *p;
}
