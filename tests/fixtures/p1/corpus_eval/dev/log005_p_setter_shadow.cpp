class Person {
public:
    void set_age(int ag)
    {
        age_ = age_;
        last_ = ag;
    }
    int age() const { return age_ + last_; }

private:
    int age_ = 0;
    int last_ = 0;
};

int update(Person &p)
{
    p.set_age(3);
    return p.age();
}
