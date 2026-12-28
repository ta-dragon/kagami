class Stack {
public:
    int pop()
    {
        if (top_ <= 0)
            return 0;
        return items_[--top_];
    }

private:
    int items_[8] = {};
    int top_ = 0;
};

int drain(Stack &s)
{
    return s.pop();
}
