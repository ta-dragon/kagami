
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
int sqlite3_prepare_v2(sqlite3 *, const char *, int, sqlite3_stmt **, const char **);
int sqlite3_bind_text(sqlite3_stmt *, int, const char *, int, void (*)(void *));
int sqlite3_bind_int(sqlite3_stmt *, int, int);
int sqlite3_step(sqlite3_stmt *);
int sqlite3_finalize(sqlite3_stmt *);
int sqlite3_exec(sqlite3 *, const char *, void *, void *, char **);

/* 29: realpath and a prefix check */
static void show_document(const char *name) {
  char full[PATH_MAX];
  char path[PATH_MAX];
  int n = snprintf(path, sizeof path, "/srv/docs/%s", name);
  if (n < 0 || (size_t)n >= sizeof path)
    return;
  if (!realpath(path, full))
    return;
  if (strncmp(full, "/srv/docs/", 10) != 0)
    return;
  FILE *f = fopen(full, "r");
  if (!f)
    return;
  int c;
  while ((c = fgetc(f)) != EOF)
    putchar(c);
  fclose(f);
}

/* 30: basename strips directories */
static void open_log(const char *name) {
  char copy[256];
  char path[512];
  if (strlen(name) >= sizeof copy)
    return;
  strcpy(copy, name);
  const char *base = basename(copy);
  if (strcmp(base, "..") == 0 || strcmp(base, ".") == 0)
    return;
  snprintf(path, sizeof path, "/var/log/app/%s", base);
  FILE *f = fopen(path, "a");
  if (f) {
    fputs("opened\n", f);
    fclose(f);
  }
}

/* 31: no separators allowed */
static bool plain_name(const char *s) {
  if (*s == '\0' || *s == '.')
    return false;
  for (; *s; s++) {
    if (!isalnum((unsigned char)*s) && *s != '_' && *s != '.')
      return false;
  }
  return true;
}

static void load_profile(void) {
  char name[64];
  char path[128];
  if (!fgets(name, sizeof name, stdin))
    return;
  name[strcspn(name, "\n")] = '\0';
  if (!plain_name(name))
    return;
  snprintf(path, sizeof path, "profiles/%s", name);
  FILE *f = fopen(path, "r");
  if (f)
    fclose(f);
}

/* 32: rejects slashes and dot-dot */
static void remove_cache(const char *entry) {
  char path[300];
  if (strchr(entry, '/') != NULL || strstr(entry, "..") != NULL)
    return;
  if (snprintf(path, sizeof path, "cache/%s", entry) >= (int)sizeof path)
    return;
  unlink(path);
}

/* 33: allow list of files */
static void read_config(const char *which) {
  static const char *const allowed[] = {"app.conf", "db.conf", "log.conf"};
  for (size_t i = 0; i < sizeof allowed / sizeof allowed[0]; i++) {
    if (strcmp(which, allowed[i]) == 0) {
      FILE *f = fopen(allowed[i], "r");
      if (f)
        fclose(f);
      return;
    }
  }
}

/* 34: execv with a fixed program, input only as an argument */
static void run_ping(const char *host) {
  char *argv[] = {"ping", "-c", "1", (char *)host, NULL};
  pid_t pid = fork();
  if (pid == 0) {
    execv("/bin/ping", argv);
    _exit(127);
  }
  if (pid > 0)
    waitpid(pid, NULL, 0);
}

/* 35: execl with a fixed program */
static void run_convert(const char *file) {
  if (file[0] == '-')
    return;
  pid_t pid = fork();
  if (pid == 0) {
    execl("/usr/bin/convert", "convert", "--", file, "out.png", (char *)NULL);
    _exit(127);
  }
  if (pid > 0)
    waitpid(pid, NULL, 0);
}

/* 36: a command chosen from constants */
static void run_report(const char *kind) {
  const char *cmd = NULL;
  if (strcmp(kind, "disk") == 0)
    cmd = "df -h";
  else if (strcmp(kind, "mem") == 0)
    cmd = "free -m";
  if (cmd)
    system(cmd);
}

/* 37: a number formatted into a command */
static void kill_job(const char *arg) {
  char cmd[64];
  long pid = strtol(arg, NULL, 10);
  if (pid <= 1)
    return;
  snprintf(cmd, sizeof cmd, "kill %ld", pid);
  system(cmd);
}

/* 38: parameterised SQL */
static int find_user(sqlite3 *db, const char *name, int age) {
  sqlite3_stmt *st = NULL;
  if (sqlite3_prepare_v2(db, "SELECT id FROM users WHERE name = ? AND age > ?", -1, &st, NULL) != 0)
    return -1;
  sqlite3_bind_text(st, 1, name, -1, NULL);
  sqlite3_bind_int(st, 2, age);
  int rc = sqlite3_step(st);
  sqlite3_finalize(st);
  return rc;
}

/* 39: a numeric id in SQL text */
static void delete_row(sqlite3 *db, const char *arg) {
  char sql[96];
  int id = atoi(arg);
  snprintf(sql, sizeof sql, "DELETE FROM items WHERE id = %d", id);
  sqlite3_exec(db, sql, NULL, NULL, NULL);
}

/* 40: the input is printed, never used as a format */
static void greet(void) {
  char who[40];
  if (scanf("%39s", who) == 1) {
    printf("hello %s\n", who);
    fputs(who, stdout);
    puts(who);
    printf("%.10s\n", who);
  }
}

/* 41: snprintf with truncation check, then used */
static void backup(const char *name) {
  char dst[64];
  int n = snprintf(dst, sizeof dst, "%s.bak", name);
  if (n < 0 || n >= (int)sizeof dst) {
    fputs("name too long\n", stderr);
    return;
  }
  printf("%s\n", dst);
}

/* 42: length checked before the copy */
static void keep_title(const char *title) {
  static char saved[32];
  if (strlen(title) >= sizeof saved) {
    fputs("title too long\n", stderr);
    return;
  }
  strcpy(saved, title);
  puts(saved);
}

/* 43: strncat into the room that is left */
static void join(const char *a, const char *b) {
  char out[64];
  out[0] = '\0';
  strncat(out, a, sizeof out - 1);
  strncat(out, b, sizeof out - strlen(out) - 1);
  puts(out);
}

/* 44: an allocation that fits the copy */
static char *duplicate(const char *s) {
  size_t n = strlen(s) + 1;
  char *d = malloc(n);
  if (d)
    memcpy(d, s, n);
  return d;
}

int main(int argc, char **argv) {
  if (argc < 3)
    return 1;
  show_document(argv[1]);
  open_log(argv[1]);
  load_profile();
  remove_cache(argv[2]);
  read_config(argv[1]);
  run_ping(argv[1]);
  run_convert(argv[2]);
  run_report(argv[1]);
  kill_job(argv[2]);
  printf("%d\n", find_user(NULL, argv[1], atoi(argv[2])));
  delete_row(NULL, argv[1]);
  greet();
  backup(argv[1]);
  keep_title(argv[2]);
  join(argv[1], argv[2]);
  char *d = duplicate(argv[1]);
  if (d)
    puts(d);
  free(d);
  return 0;
}
