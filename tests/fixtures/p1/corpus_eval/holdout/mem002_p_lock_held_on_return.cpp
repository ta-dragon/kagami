extern "C" {
typedef struct { int state; } pthread_mutex_t;
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
}

static pthread_mutex_t guard;
static int depth;

bool push()
{
    pthread_mutex_lock(&guard);
    if (depth >= 16)
        return false;
    ++depth;
    pthread_mutex_unlock(&guard);
    return true;
}
