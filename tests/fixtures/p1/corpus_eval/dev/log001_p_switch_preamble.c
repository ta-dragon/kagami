static int entered;

int decode(int op)
{
    switch (op) {
        entered++;
    case 1:
        return 10;
    default:
        return 0;
    }
}
