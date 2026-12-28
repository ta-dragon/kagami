static int traced;
int trace_on;

int trace(int x)
{
    if (trace_on) {
        traced = x;
    }
    return traced;
}
