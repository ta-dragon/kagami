struct Guard {
    explicit Guard(int &d) : depth(d) { ++depth; }
    ~Guard() { --depth; }
    int &depth;
};

int enter(int &depth)
{
    Guard guard(depth);
    return depth;
}
