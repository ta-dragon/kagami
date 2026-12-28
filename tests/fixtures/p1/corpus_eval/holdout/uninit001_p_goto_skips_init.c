int shutdown(int force)
{
    int status;
    if (force)
        goto out;
    status = 1;
out:
    return status;
}
