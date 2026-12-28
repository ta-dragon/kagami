#include <stddef.h>

class View {
public:
    const char *end() const
    {
        const char *p = nullptr;
        return p + size_;
    }

private:
    int size_ = 8;
};

const char *tail(const View &v)
{
    return v.end();
}
