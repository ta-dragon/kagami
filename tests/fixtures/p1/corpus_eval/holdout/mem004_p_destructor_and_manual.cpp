class Owner {
public:
    explicit Owner(int *p) : p_(p) {}
    ~Owner() { delete p_; }
    Owner(const Owner &) = delete;
    Owner &operator=(const Owner &) = delete;

private:
    int *p_;
};

void run()
{
    int *raw = new int(3);
    Owner owner(raw);
    delete raw;
}
