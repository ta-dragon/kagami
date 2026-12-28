static int audit;

int finish(int rc)
{
    audit++;
    return rc;
    audit--;
}
