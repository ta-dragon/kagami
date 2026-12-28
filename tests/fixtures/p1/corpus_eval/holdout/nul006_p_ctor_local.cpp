#include <stddef.h>

class Logger {
public:
    void open()
    {
        const char *path = nullptr;
        if (path != nullptr)
            opened_ = true;
    }
    bool opened() const { return opened_; }

private:
    bool opened_ = false;
};

bool start(Logger &log)
{
    log.open();
    return log.opened();
}
