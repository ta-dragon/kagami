static int channels(int enabled)
{
    return enabled ? 2 : 0;
}

int per_channel(int frames)
{
    return frames / channels(0);
}
