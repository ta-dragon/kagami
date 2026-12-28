class Timer {
public:
    int elapsed() const { return ticks_; }

private:
    int ticks_ = 0;
};

int stop(Timer *t)
{
    static Timer idle;
    delete t;
    t = &idle;
    return t->elapsed();
}
