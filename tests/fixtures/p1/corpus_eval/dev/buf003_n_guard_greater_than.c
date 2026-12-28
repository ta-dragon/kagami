static char page[64];

void put(int pos, char c)
{
    if (pos < 0 || pos > 63)
        return;
    page[pos] = c;
}
