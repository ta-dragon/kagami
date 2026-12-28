class Sequence {
public:
    int advance()
    {
        if (last_ == 2147483647)
            last_ = 0;
        else
            ++last_;
        return last_;
    }

private:
    int last_ = 0;
};

int step(Sequence &s)
{
    return s.advance();
}
