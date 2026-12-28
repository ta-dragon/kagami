struct Item {
    int n = 0;
};
Item *try_make();

int use_item()
{
    Item *it = try_make();
    if (it == nullptr)
        return -1;
    return it->n;
}
