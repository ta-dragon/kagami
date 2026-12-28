struct header { int type; int flags; };

int copied_flags(void)
{
    struct header a = { 2, 3 };
    struct header b;
    b = a;
    return b.flags;
}
