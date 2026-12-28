#define NAME_CAP 8

void blank_name(char *out)
{
    char name[NAME_CAP];
    for (int i = 0; i < NAME_CAP; i++)
        name[i] = ' ';
    *out = name[0];
}
