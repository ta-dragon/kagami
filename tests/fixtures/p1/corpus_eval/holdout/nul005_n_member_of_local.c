#include <stddef.h>

struct window { char *title; int w; };

int init_window(char *title)
{
    struct window win = { .w = 0 };
    if (win.title == NULL)
        win.w = 1;
    else
        win.w = 2;
    win.title = title;
    return win.w + (win.title != NULL);
}
