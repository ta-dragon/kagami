// A small stand-in for the standard library: declarations, the same on every host.
typedef __SIZE_TYPE__ size_t;
extern "C" int printf(const char *, ...);

namespace std {
typedef __SIZE_TYPE__ size_t;
typedef long streamsize;

struct exception {
  virtual const char *what() const;
};
struct invalid_argument : exception {
  explicit invalid_argument(const char *);
};
struct out_of_range : exception {
  explicit out_of_range(const char *);
};
struct nullopt_t {
  explicit nullopt_t() = default;
};
inline constexpr nullopt_t nullopt{};
template <class T> struct optional {
  optional();
  optional(nullopt_t);
  optional(const T &);
  explicit operator bool() const;
  T &operator*();
};

template <class T> struct numeric_limits {
  static constexpr T max() { return T(__LONG_LONG_MAX__); }
};

struct string {
  static constexpr size_t npos = static_cast<size_t>(-1);
  string();
  string(const char *);
  string(const string &);
  string(size_t, char);
  string &operator=(const string &);
  bool empty() const;
  size_t size() const;
  size_t length() const;
  const char *c_str() const;
  const char *begin() const;
  const char *end() const;
  const char *data() const;
  const char &operator[](size_t) const;
  char &operator[](size_t);
  size_t find(char) const;
  size_t find(const char *) const;
  size_t find_first_of(const char *) const;
  size_t find_first_not_of(const char *) const;
  string substr(size_t, size_t = npos) const;
  int compare(const char *) const;
  string &operator+=(const string &);
};
string operator+(const char *, const string &);
string operator+(const string &, const char *);
string operator+(const string &, const string &);
bool operator==(const string &, const char *);
bool operator==(const string &, const string &);
bool operator!=(const string &, const char *);

template <class E> struct initializer_list {
  const E *first;
  size_t count;
};
template <class T> struct vector {
  vector();
  explicit vector(size_t);
  size_t size() const;
  bool empty() const;
  void push_back(const T &);
  void reserve(size_t);
  void assign(size_t, const T &);
  vector(initializer_list<T>);
  T *data();
  T &operator[](size_t);
  const T &operator[](size_t) const;
  T &at(size_t);
  const T &at(size_t) const;
  T *begin() const;
  T *end() const;
};
template <class T> struct set {
  struct iterator {
    bool operator==(const iterator &) const;
    bool operator!=(const iterator &) const;
  };
  set(const char *, const char *, const char *);
  size_t count(const T &) const;
  iterator find(const T &) const;
  iterator end() const;
};
template <class K, class V> struct map {
  struct pair {
    K first;
    V second;
  };
  struct iterator {
    bool operator==(const iterator &) const;
    bool operator!=(const iterator &) const;
    pair *operator->() const;
  };
  struct entry {
    const char *key, *value;
  };
  map(entry, entry);
  map();
  V &operator[](const K &);
  iterator find(const K &) const;
  iterator end() const;
};
template <class T> struct unique_ptr {
  T &operator[](size_t) const;
  T *get() const;
};
template <class T> struct unique_ptr<T[]> {
  T &operator[](size_t) const;
  T *get() const;
};
template <class T> unique_ptr<T> make_unique(size_t);

struct istream {
  explicit operator bool() const;
  istream &operator>>(int &);
  istream &operator>>(long &);
  istream &operator>>(long long &);
  istream &operator>>(unsigned &);
  istream &operator>>(size_t &);
  istream &operator>>(string &);
  istream &read(char *, long);
};
struct ostream {
  ostream &operator<<(double);
  ostream &operator<<(int);
  ostream &operator<<(long);
  ostream &operator<<(long long);
  ostream &operator<<(unsigned);
  ostream &operator<<(size_t);
  ostream &operator<<(char);
  ostream &operator<<(const char *);
  ostream &operator<<(const string &);
};
extern istream cin;
extern ostream cout, cerr;
istream &getline(istream &, string &);
istream &getline(istream &, string &, char);

struct ifstream : istream {
  explicit ifstream(const string &);
  explicit ifstream(const char *);
  bool good() const;
};
struct istringstream : istream {
  explicit istringstream(const string &);
};

int stoi(const string &);
char *getenv(const char *);
int system(const char *);
template <class T> const T &min(const T &, const T &);
template <class T> const T &max(const T &, const T &);
template <class T> const T &clamp(const T &, const T &, const T &);
bool all_of(const char *, const char *, bool (*)(unsigned char));
bool any_of(const char *, const char *, bool (*)(unsigned char));
bool none_of(const char *, const char *, bool (*)(unsigned char));
template <class I, class T> I find(I, I, const T &);
template <class T, size_t N> struct array {
  T items[N];
  T &operator[](size_t);
  const T &operator[](size_t) const;
  T &at(size_t);
  constexpr size_t size() const { return N; }
};
int isalnum(int);
int isdigit(int);
int atoi(const char *);
long strtol(const char *, char **, int);
int snprintf(char *, size_t, const char *, ...);
int fprintf(void *, const char *, ...);
void *memcpy(void *, const void *, size_t);
int puts(const char *);
}
using std::size_t;
