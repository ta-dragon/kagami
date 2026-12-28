class Reader {
public:
    Reader() : cursor_(&data_) {}
    int read() const
    {
        return *cursor_;
    }

private:
    int data_ = 4;
    const int *cursor_;
};

int first()
{
    Reader r;
    return r.read();
}
