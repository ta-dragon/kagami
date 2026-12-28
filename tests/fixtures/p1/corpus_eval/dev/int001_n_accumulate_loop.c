int budget(int rounds)
{
    int total = 0;
    for (int i = 0; i < rounds; i++) {
        if (total > 2147483647 - 1000000000)
            return 2147483647;
        total += 1000000000;
    }
    return total;
}
