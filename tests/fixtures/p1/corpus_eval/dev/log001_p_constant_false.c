static int traced;

int trace(int x)
{
    if (0) {
        traced += x;
    }
    return x;
}
