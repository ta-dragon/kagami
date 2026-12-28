struct task { int id; int retries; };

static void task_init(struct task *t, int id)
{
    t->id = id;
}

int fresh_retries(void)
{
    struct task t;
    task_init(&t, 1);
    return t.retries;
}
