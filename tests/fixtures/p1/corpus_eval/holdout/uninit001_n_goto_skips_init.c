int shutdown(int force)
{
    int status = 0;
    if (force)
        goto out;
    status = 1;
out:
    return status;
}
