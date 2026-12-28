static int recorded;

void reject(int reason)
{
    if (reason < 0)
        throw reason;
    recorded = reason;
}
