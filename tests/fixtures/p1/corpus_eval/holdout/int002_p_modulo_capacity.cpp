class Ring {
public:
    int slot(int seq) const
    {
        return seq % capacity_;
    }

private:
    int capacity_ = 0;
};

int place()
{
    Ring r;
    return r.slot(7);
}
