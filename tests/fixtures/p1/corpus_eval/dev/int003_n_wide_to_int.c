int file_size(long long bytes)
{
    if (bytes > 2147483647LL)
        bytes = 2147483647LL;
    if (bytes < 0)
        bytes = 0;
    return (int)bytes;
}
