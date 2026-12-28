#include <stddef.h>

class View {
public:
    View(const char *data, int size) : data_(data), size_(size) {}
    const char *end() const
    {
        return data_ ? data_ + size_ : nullptr;
    }

private:
    const char *data_;
    int size_;
};

const char *tail(const char (&text)[6])
{
    return View(text, 5).end();
}
