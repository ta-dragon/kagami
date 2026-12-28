int do_step(void);

int run_step(void)
{
    int rc = do_step();
    if (rc != 0)
        return rc;
    rc = do_step();
    if (rc != 0)
        return -1;
    return 0;
}
