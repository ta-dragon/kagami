struct Item {
    int n = 0;
};

Item *make_item()
{
    Item *it = new Item;
    if (it == nullptr)
        return nullptr;
    return it;
}
