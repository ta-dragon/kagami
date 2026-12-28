static int failures;
int start_device(void);

void setup(void)
{
    int status = start_device();
    if (status < 0)
        failures++;
}
