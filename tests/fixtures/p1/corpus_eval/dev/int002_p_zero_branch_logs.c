int warnings;

int per_item(int total, int count)
{
    if (count == 0)
        warnings++;
    return total / count;
}
