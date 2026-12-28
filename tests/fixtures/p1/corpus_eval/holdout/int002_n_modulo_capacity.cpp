class Ring {
public:
    int slot(int seq) const
    {
        return seq % capacity_;
    }

private:
    int capacity_ = 8;
};

int place()
{
    Ring r;
    return r.slot(7);
}
