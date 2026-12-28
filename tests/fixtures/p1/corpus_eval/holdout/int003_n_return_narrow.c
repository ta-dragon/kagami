unsigned short page_bytes(void)
{
    int pages = 1;
    int size = 4096;
    return pages * size;
}
