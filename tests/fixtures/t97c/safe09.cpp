
static bool all_alnum(const std::string &s) {
  return !s.empty() && std::all_of(s.begin(), s.end(),
                                   [](unsigned char c) { return std::isalnum(c) != 0; });
}

void run_backup() {
  std::string db;
  std::cin >> db;
  if (!all_alnum(db))
    return;
  std::string cmd = "pg_dump " + db;
  std::system(cmd.c_str());
}

void only_listed_characters() {
  std::string user;
  std::cin >> user;
  if (user.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos)
    return;
  std::system(("finger " + user).c_str());
}

void equals_allow_list() {
  const char *env = std::getenv("ACTION");
  if (!env)
    return;
  std::string action = env;
  if (action == "start" || action == "stop" || action == "status") {
    std::string cmd = "service app " + action;
    std::system(cmd.c_str());
  }
}

void set_allow_list() {
  static const std::set<std::string> allowed = {"ls", "date", "uptime"};
  std::string c;
  std::getline(std::cin, c);
  if (allowed.count(c) == 0)
    return;
  std::system(c.c_str());
}

void range_loop_check() {
  std::string name;
  std::cin >> name;
  for (char c : name) {
    if (c == '/' || c == '\\')
      return;
  }
  if (name == "." || name == "..")
    return;
  std::ifstream in("files/" + name);
  std::cout << in.good() << '\n';
}

std::optional<int> parse_index(const std::string &text, int limit) {
  int value = 0;
  try {
    value = std::stoi(text);
  } catch (const std::invalid_argument &) {
    return std::nullopt;
  } catch (const std::out_of_range &) {
    return std::nullopt;
  }
  if (value < 0 || value >= limit)
    return std::nullopt;
  return value;
}

void optional_index() {
  static int slots[32];
  std::string text;
  std::cin >> text;
  if (auto i = parse_index(text, 32))
    slots[*i] += 1;
  std::cout << slots[0] << '\n';
}

class Count {
 public:
  explicit Count(long v) : value_(v) {
    if (v < 0 || v > 4096)
      throw std::out_of_range("count");
  }
  long get() const { return value_; }

 private:
  long value_;
};

void class_invariant() {
  long v = 0;
  std::cin >> v;
  try {
    Count n(v);
    std::vector<char> buf(static_cast<size_t>(n.get()));
    std::cout << buf.size() << '\n';
  } catch (const std::out_of_range &e) {
    std::cerr << e.what() << '\n';
  }
}

void limits_check() {
  long long a = 0, b = 0;
  if (!(std::cin >> a >> b) || a < 0 || b <= 0)
    return;
  if (a > std::numeric_limits<long long>::max() / b)
    return;
  std::cout << a * b << '\n';
}

void unique_buffer() {
  size_t n = 0;
  if (!(std::cin >> n) || n == 0 || n > (1u << 20))
    return;
  auto data = std::make_unique<unsigned char[]>(n);
  std::cin.read(reinterpret_cast<char *>(data.get()), static_cast<std::streamsize>(n));
  std::cout << static_cast<int>(data[n - 1]) << '\n';
}

void reserve_checked() {
  unsigned n = 0;
  std::cin >> n;
  n = std::min(n, 1000u);
  std::vector<int> v;
  v.reserve(n);
  for (unsigned i = 0; i < n; ++i)
    v.push_back(static_cast<int>(i));
  std::cout << v.size() << '\n';
}

int main() {
  run_backup();
  only_listed_characters();
  equals_allow_list();
  set_allow_list();
  range_loop_check();
  optional_index();
  class_invariant();
  limits_check();
  unique_buffer();
  reserve_checked();
  return 0;
}
