static int entered;

int decode(int op)
{
    entered++;
    switch (op) {
    case 1:
        return 10;
    default:
        return entered;
    }
}
