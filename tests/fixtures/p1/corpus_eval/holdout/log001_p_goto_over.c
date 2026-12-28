static int skipped;

int jump(int x)
{
    goto end;
    skipped = x;
end:
    return x;
}
