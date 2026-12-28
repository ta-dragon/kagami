#include <stddef.h>

const char *display_name(const char *given)
{
    const char *name = given;
    if (!name)
        name = "anonymous";
    return name;
}
