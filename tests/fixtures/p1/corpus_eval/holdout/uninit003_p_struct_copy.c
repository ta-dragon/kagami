struct header { int type; int flags; };

int copied_flags(void)
{
    struct header a;
    struct header b;
    a.type = 2;
    b = a;
    return b.flags;
}
