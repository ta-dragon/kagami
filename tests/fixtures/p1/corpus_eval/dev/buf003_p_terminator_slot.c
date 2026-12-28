char terminate(void)
{
    char name[16] = {0};
    name[sizeof name] = '\0';
    return name[0];
}
