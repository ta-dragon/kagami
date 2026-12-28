class Gain {
public:
    void boost()
    {
        int wanted = 40000;
        value_ = static_cast<short>(wanted);
    }
    short value() const { return value_; }

private:
    short value_ = 0;
};

int apply(Gain &g)
{
    g.boost();
    return g.value();
}
