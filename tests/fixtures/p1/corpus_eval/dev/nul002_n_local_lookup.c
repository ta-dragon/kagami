#include <stddef.h>

struct user { int id; int age; };
static struct user table[4];

static struct user *find_user(int id)
{
    for (int i = 0; i < 4; i++)
        if (table[i].id == id)
            return &table[i];
    return NULL;
}

int age_of(int id)
{
    struct user *u = find_user(id);
    return u ? u->age : -1;
}
