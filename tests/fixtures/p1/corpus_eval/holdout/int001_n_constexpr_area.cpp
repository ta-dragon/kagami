struct Image {
    int width = 70000;
    int height = 70000;
};

long long pixel_count()
{
    Image img;
    return static_cast<long long>(img.width) * img.height;
}
