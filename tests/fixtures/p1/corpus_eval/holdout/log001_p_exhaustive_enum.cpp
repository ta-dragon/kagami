static int stray;

int rank(int level)
{
    if (level > 5) {
        return 2;
    } else if (level > 0) {
        return 1;
    } else {
        return 0;
    }
    stray = level;
}
