unsigned short page_bytes(void)
{
    int pages = 16;
    int size = 4096;
    return pages * size;
}
