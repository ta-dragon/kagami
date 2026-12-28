class Readings {
public:
    int latest() const
    {
        const int count = static_cast<int>(sizeof values_ / sizeof values_[0]);
        return values_[count - 1];
    }

private:
    int values_[5] = {1, 2, 3, 4, 5};
};

int newest(const Readings &r)
{
    return r.latest();
}
