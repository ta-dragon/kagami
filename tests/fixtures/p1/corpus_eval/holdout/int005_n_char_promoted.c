int widen(unsigned char b, int amount)
{
    if (amount < 0 || amount > 23)
        return 0;
    return b << amount;
}
