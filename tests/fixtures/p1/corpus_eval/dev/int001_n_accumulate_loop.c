int budget(void)
{
    int total = 0;
    for (int i = 0; i < 4; i++) {
        if (total > 2147483647 - 1000000000)
            return 2147483647;
        total += 1000000000;
    }
    return total;
}
