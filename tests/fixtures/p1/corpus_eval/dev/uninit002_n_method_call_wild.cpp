struct Motor {
    int speed = 0;
    void stop() { speed = 0; }
};

void halt()
{
    Motor *m;
    m = new Motor;
    m->stop();
    delete m;
}
