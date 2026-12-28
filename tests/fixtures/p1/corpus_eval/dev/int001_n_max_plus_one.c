int next_id(int id)
{
    if (id < 2147483647)
        id = id + 1;
    return id;
}
