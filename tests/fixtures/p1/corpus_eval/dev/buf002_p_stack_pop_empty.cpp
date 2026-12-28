class Stack {
public:
    int pop_empty()
    {
        int top = 0;
        return items_[top - 1];
    }

private:
    int items_[8] = {};
};

int drain(Stack &s)
{
    return s.pop_empty();
}
