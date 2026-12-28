class Person {
public:
    void set_age(int age)
    {
        this->age = age;
    }
    int get() const { return age; }

private:
    int age = 0;
};

int update(Person &p)
{
    p.set_age(3);
    return p.get();
}
