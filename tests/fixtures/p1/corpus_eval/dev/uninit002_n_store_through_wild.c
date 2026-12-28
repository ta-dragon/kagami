int record(int v)
{
    int cell = 0;
    int *slot = &cell;
    *slot = v;
    return cell;
}
