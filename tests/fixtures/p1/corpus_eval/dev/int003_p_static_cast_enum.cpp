typedef unsigned char u8;

u8 header_size()
{
    constexpr int kHeader = 512;
    return static_cast<u8>(kHeader);
}
