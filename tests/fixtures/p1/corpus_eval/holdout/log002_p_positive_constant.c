static int failures;

void setup(void)
{
    int status = 1;
    if (status < 0)
        failures++;
}
