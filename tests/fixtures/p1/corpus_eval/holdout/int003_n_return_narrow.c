unsigned short page_bytes(int pages)
{
    if (pages < 0 || pages > 15)
        return 0;
    return pages * 4096;
}
