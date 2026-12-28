class Bucket {
public:
    Bucket() : used_(0) {}
    bool full() const
    {
        return used_ >= limit_;
    }

private:
    int used_;
    int limit_ = 16;
};

bool check()
{
    Bucket b;
    return b.full();
}
