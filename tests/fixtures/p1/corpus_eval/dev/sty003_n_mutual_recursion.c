static int is_odd(int n);

static int is_even(int n)
{
    return n == 0 ? 1 : is_odd(n - 1);
}

static int is_odd(int n)
{
    return n == 0 ? 0 : is_even(n - 1);
}

int parity(int n)
{
    return is_odd(n > 0 && n < 100 ? n : 0);
}
