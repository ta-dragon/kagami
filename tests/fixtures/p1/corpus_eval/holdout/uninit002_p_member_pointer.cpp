class Reader {
public:
    Reader() {}
    int read() const
    {
        return *cursor_;
    }

private:
    const int *cursor_;
};

int first()
{
    Reader r;
    return r.read();
}
