class Ring {
public:
    explicit Ring(int capacity) : capacity_(capacity) {}
    int slot(int seq) const
    {
        return capacity_ ? seq % capacity_ : seq;
    }

private:
    int capacity_;
};

int place(int n)
{
    Ring r(n > 0 ? n : 0);
    return r.slot(7);
}
