int next_token(int c)
{
    static int history;
    int changed = history != c;
    history = c;
    return changed;
}
