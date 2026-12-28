void parse_block(int size)
{
    if (size > 32)
        throw size;
    char *buffer = new char[32];
    buffer[0] = 0;
    delete[] buffer;
}
