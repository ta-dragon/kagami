static int low(long v)
{
    return (int)(v % 1000);
}

int send(void)
{
    return low(70000);
}
