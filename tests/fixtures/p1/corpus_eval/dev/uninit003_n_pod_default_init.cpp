struct Options {
    int a;
    int b;
};

int second_option()
{
    Options o{};
    o.a = 1;
    return o.b;
}
