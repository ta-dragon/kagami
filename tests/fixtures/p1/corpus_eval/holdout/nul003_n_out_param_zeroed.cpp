#include <stddef.h>

static int fallback = 7;

static void retarget(int *&ref)
{
    ref = &fallback;
}

int use_after_retarget()
{
    int *view = nullptr;
    retarget(view);
    return *view;
}
