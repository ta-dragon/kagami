void parse_block(int size)
{
    char *buffer = new char[32];
    if (size > 32)
        throw size;
    buffer[0] = 0;
    delete[] buffer;
}
