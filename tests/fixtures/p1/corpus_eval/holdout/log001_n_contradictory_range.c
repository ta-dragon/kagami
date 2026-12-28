int bucket(int x)
{
    if (x > 10) {
        if (x < 50)
            return 99;
        return 2;
    }
    return 1;
}
