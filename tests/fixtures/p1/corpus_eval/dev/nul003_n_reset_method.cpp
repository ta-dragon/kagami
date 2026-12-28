class Cursor {
public:
    int restart()
    {
        at_ = nullptr;
        at_ = &zero_;
        return *at_;
    }

private:
    int zero_ = 0;
    const int *at_ = nullptr;
};

int again(Cursor &c)
{
    return c.restart();
}
