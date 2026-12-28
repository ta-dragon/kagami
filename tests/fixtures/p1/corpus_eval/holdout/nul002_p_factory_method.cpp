#include <stddef.h>

struct Entry {
    int key;
    int hits;
};

class Registry {
public:
    Entry *find(int key)
    {
        for (Entry &e : entries_)
            if (e.key == key)
                return &e;
        return nullptr;
    }

private:
    Entry entries_[3] = {{1, 0}, {2, 0}, {3, 0}};
};

void touch(Registry &r, int key)
{
    r.find(key)->hits += 1;
}
