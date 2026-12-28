class Timer {
public:
    int elapsed() const { return ticks_; }

private:
    int ticks_ = 0;
};

int stop(Timer *t)
{
    delete t;
    return t->elapsed();
}
