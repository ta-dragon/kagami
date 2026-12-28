class Tag {
public:
    Tag() : text_(new char[1]{}) {}
    ~Tag() { delete[] text_; }
    Tag(const Tag &) = delete;
    Tag &operator=(const Tag &) = delete;
    void clear()
    {
        delete[] text_;
        text_ = new char[1]{};
    }

private:
    char *text_;
};

void wipe(Tag &t)
{
    t.clear();
}
