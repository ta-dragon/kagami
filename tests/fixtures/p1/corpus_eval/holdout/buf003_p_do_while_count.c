void stamp(int *out)
{
    int marks[4];
    int i = 0;
    do {
        marks[i] = i;
        i++;
    } while (i <= 4);
    *out = marks[0];
}
