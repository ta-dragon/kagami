#include <stddef.h>

class Logger {
public:
    explicit Logger(const char *path) : path_(path) {}
    void open()
    {
        const char *path = path_;
        if (path != nullptr)
            opened_ = true;
    }
    bool opened() const { return opened_; }

private:
    const char *path_;
    bool opened_ = false;
};

bool start(Logger &log)
{
    log.open();
    return log.opened();
}
