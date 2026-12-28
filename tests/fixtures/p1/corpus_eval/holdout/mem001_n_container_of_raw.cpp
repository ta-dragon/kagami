class Pool {
public:
    Pool() : first_(new int(1)), second_(new int(2)) {}
    ~Pool()
    {
        delete first_;
        delete second_;
    }
    Pool(const Pool &) = delete;
    Pool &operator=(const Pool &) = delete;
    int sum() const { return *first_ + *second_; }

private:
    int *first_;
    int *second_;
};

int use_pool()
{
    Pool pool;
    return pool.sum();
}
