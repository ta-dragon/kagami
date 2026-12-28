#include <stddef.h>

const char *display_name(const char *given)
{
    const char *name;
    if (!name)
        name = "anonymous";
    else
        name = given;
    return name;
}
