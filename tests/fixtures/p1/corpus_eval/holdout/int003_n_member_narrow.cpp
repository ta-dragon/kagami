class Gain {
public:
    void boost()
    {
        int wanted = 40000;
        value_ = wanted;
    }
    long long value() const { return value_; }

private:
    long long value_ = 0;
};

long long apply(Gain &g)
{
    g.boost();
    return g.value();
}
