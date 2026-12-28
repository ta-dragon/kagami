#include <stddef.h>

namespace std {
struct nothrow_t {
    explicit nothrow_t() = default;
};
extern const nothrow_t nothrow;
} // namespace std
void *operator new(size_t, const std::nothrow_t &) noexcept;

int *make_cell()
{
    int *cell = new (std::nothrow) int(0);
    *cell = 4;
    return cell;
}
