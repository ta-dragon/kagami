static int audit;

int finish(int rc)
{
    audit++;
    if (rc != 0)
        return rc;
    audit--;
    return 0;
}
