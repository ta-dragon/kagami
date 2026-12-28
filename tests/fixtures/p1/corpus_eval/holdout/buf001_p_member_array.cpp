class History {
public:
    void record(int v)
    {
        items_[20] = v;
    }
    int first() const { return items_[0]; }

private:
    int items_[4] = {};
};

int log_one(History &h)
{
    h.record(1);
    return h.first();
}
