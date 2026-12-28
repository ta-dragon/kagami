extern "C" {
typedef struct { int state; } pthread_mutex_t;
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);
}

static pthread_mutex_t guard;
static int depth;

struct Lock {
    Lock() { pthread_mutex_lock(&guard); }
    ~Lock() { pthread_mutex_unlock(&guard); }
};

bool push()
{
    Lock lock;
    if (depth >= 16)
        return false;
    ++depth;
    return true;
}
