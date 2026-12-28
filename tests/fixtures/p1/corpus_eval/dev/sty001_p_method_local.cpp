class Grid {
public:
    int cells() const
    {
        int padding;
        return w_ * h_;
    }

private:
    int w_ = 3;
    int h_ = 4;
};

int size_of(const Grid &g)
{
    return g.cells();
}
