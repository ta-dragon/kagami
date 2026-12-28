struct Frame {
    int *pixels = nullptr;
};

void discard(bool flush)
{
    Frame *f = new Frame;
    if (flush)
        delete f;
    else
        delete f;
}
