class History {
public:
    void record(int v)
    {
        items_[next_ % 4] = v;
        next_ = (next_ + 1) % 4;
    }
    int first() const { return items_[0]; }

private:
    int items_[4] = {};
    unsigned next_ = 0;
};

int log_one(History &h)
{
    h.record(1);
    return h.first();
}
