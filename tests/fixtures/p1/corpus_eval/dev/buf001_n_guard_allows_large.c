static int table[32];

int lookup(unsigned i)
{
    unsigned slot = i % (sizeof table / sizeof table[0]);
    return table[slot];
}
