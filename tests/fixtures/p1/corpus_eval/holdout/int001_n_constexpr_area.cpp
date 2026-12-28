struct Image {
    int width = 7000;
    int height = 7000;
};

long long pixel_count()
{
    Image img;
    return img.width * img.height;
}
