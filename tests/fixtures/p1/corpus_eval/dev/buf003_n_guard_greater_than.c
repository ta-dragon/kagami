static char page[64];

void put(int pos, char c)
{
    if (pos >= 0 && pos < (int)sizeof page)
        page[pos] = c;
}
