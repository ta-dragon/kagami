int first_negative(const int *v, int n)
{
    int i = 0;
    while (i < n) {
        if (v[i] < 0) {
            break;
            i = -1;
        }
        i++;
    }
    return i;
}
