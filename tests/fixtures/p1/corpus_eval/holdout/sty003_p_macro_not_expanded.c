static int legacy_crc(int v)
{
    return v * 31 % 101;
}

#define CRC(v) legacy_crc(v)

int checksum(int v)
{
    return v & 0x7F;
}
