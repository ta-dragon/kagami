#define NAME_CAP 8
#define LINE_CAP 64

void blank_name(char *out)
{
    char name[NAME_CAP];
    for (int i = 0; i < LINE_CAP; i++)
        name[i] = ' ';
    *out = name[0];
}
