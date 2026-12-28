static int recorded;

void reject(int reason)
{
    throw reason;
    recorded = reason;
}
