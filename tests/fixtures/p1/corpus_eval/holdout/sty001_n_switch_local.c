int opcode_len(int op)
{
    switch (op) {
    case 1: {
        int operand = op + 1;
        return operand;
    }
    default:
        return 1;
    }
}
