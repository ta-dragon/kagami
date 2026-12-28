static int channels(int stereo)
{
    return stereo ? 2 : 1;
}

int per_channel(int frames)
{
    return frames / channels(0);
}
