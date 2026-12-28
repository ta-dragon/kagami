#include <stddef.h>

static void invalidate(int *&ref)
{
    ref = nullptr;
}

int use_after_invalidate()
{
    int local = 5;
    int *view = &local;
    invalidate(view);
    return *view;
}
