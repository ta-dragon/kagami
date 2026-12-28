class Cursor {
public:
    int restart()
    {
        at_ = nullptr;
        return *at_;
    }

private:
    const int *at_ = nullptr;
};

int again(Cursor &c)
{
    return c.restart();
}
