int poll_once(void)
{
    int done;
    int rounds = 0;
    do {
        rounds++;
        done = rounds >= 3;
    } while (!done);
    return rounds;
}
