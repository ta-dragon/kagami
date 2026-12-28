static bool read_flag(int raw, bool &out)
{
    if (raw != 0 && raw != 1)
        return false;
    out = raw == 1;
    return true;
}

int enabled(int raw)
{
    bool flag = false;
    read_flag(raw, flag);
    return flag ? 1 : 0;
}
