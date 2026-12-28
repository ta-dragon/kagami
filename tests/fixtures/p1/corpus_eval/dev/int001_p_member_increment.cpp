class Sequence {
public:
    int advance()
    {
        int last = 2147483647;
        ++last;
        return last;
    }
};

int step(Sequence &s)
{
    return s.advance();
}
