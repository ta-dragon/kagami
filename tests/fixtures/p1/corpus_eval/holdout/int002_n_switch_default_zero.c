int to_units(int bytes, int kind)
{
    int unit = 512;
    switch (kind) {
    case 1:
        unit = 1024;
        break;
    case 2:
        unit = 4096;
        break;
    }
    return bytes / unit;
}
