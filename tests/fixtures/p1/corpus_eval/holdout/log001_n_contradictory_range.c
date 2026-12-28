int bucket(int x)
{
    if (x > 10 || x < 5) {
        if (x < 5)
            return 99;
        return 2;
    }
    return 1;
}
