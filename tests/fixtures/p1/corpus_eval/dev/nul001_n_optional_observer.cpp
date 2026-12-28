struct Observer {
    int events = 0;
};

int notify(Observer *obs, int code)
{
    int delivered = obs ? 1 : 0;
    if (delivered)
        obs->events = code;
    return delivered;
}
