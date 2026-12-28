int fresh_value()
{
    int *p = new int();
    int v = *p;
    delete p;
    return v;
}
