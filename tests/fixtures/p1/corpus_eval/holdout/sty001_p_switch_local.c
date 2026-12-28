int opcode_len(int op)
{
    switch (op) {
    case 1: {
        int operand;
        return 2;
    }
    default:
        return 1;
    }
}
