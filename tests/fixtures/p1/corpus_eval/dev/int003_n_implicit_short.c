int store_port(int port)
{
    if (port < 0 || port > 32767)
        return -1;
    short p = port;
    return p;
}
