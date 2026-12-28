static int skipped;

int jump(int x)
{
    if (x > 0)
        goto middle;
    goto end;
middle:
    skipped = x;
end:
    return x + skipped;
}
