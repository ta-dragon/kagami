
// 81: std::clamp
void volume() {
  static const char *const icons[5] = {"mute", "low", "mid", "high", "max"};
  int v = 0;
  if (!(std::cin >> v))
    return;
  v = std::clamp(v, 0, 4);
  std::cout << icons[v] << '\n';
}

// 82: std::min and std::max
void stars() {
  int n = 0;
  std::cin >> n;
  n = std::max(0, std::min(n, 80));
  std::string line(static_cast<size_t>(n), '*');
  std::cout << line << '\n';
}

// 83: vector sized after a check, at()
void squares() {
  int n = 0;
  if (!(std::cin >> n) || n <= 0 || n > 10000)
    return;
  std::vector<long> v(static_cast<size_t>(n));
  for (int i = 0; i < n; ++i)
    v[static_cast<size_t>(i)] = static_cast<long>(i) * i;
  std::cout << v.at(0) << '\n';
}

// 84: at() checks, the exception is caught
void lookup(const std::vector<std::string> &names) {
  size_t i = 0;
  std::cin >> i;
  try {
    std::cout << names.at(i) << '\n';
  } catch (const std::out_of_range &) {
    std::cout << "no such name\n";
  }
}

// 85: index compared with size()
void pick(const std::vector<int> &values) {
  size_t i = 0;
  if (std::cin >> i) {
    if (i < values.size())
      std::cout << values[i] << '\n';
  }
}

// 86: throw on bad input
int checked_port(const std::string &text) {
  int port = std::stoi(text);
  if (port < 1 || port > 65535)
    throw std::invalid_argument("port");
  return port;
}

void connect_to() {
  std::string text;
  std::cin >> text;
  static int uses[65536];
  try {
    int p = checked_port(text);
    ++uses[p];
    std::cout << uses[p] << '\n';
  } catch (const std::invalid_argument &e) {
    std::cout << e.what() << '\n';
  } catch (const std::out_of_range &e) {
    std::cout << e.what() << '\n';
  }
}

// 87: a class that validates in the setter
class Matrix {
 public:
  bool resize(int rows, int cols) {
    if (rows <= 0 || cols <= 0 || rows > 1000 || cols > 1000)
      return false;
    rows_ = rows;
    cols_ = cols;
    cells_.assign(static_cast<size_t>(rows * cols), 0.0);
    return true;
  }
  double get(int r, int c) const {
    if (r < 0 || r >= rows_ || c < 0 || c >= cols_)
      return 0.0;
    return cells_[static_cast<size_t>(r * cols_ + c)];
  }

 private:
  int rows_ = 0;
  int cols_ = 0;
  std::vector<double> cells_;
};

void use_matrix() {
  int r = 0, c = 0;
  std::cin >> r >> c;
  Matrix m;
  if (m.resize(r, c))
    std::cout << m.get(0, 0) << '\n';
}

// 88: a class wrapping a fixed array
class Ring {
 public:
  void push(int v) {
    data_[head_] = v;
    head_ = (head_ + 1) % data_.size();
  }
  int at(long i) const {
    size_t k = static_cast<size_t>(i < 0 ? 0 : i) % data_.size();
    return data_[k];
  }

 private:
  std::array<int, 16> data_{};
  size_t head_ = 0;
};

void use_ring() {
  Ring ring;
  long i = 0;
  int v = 0;
  while (std::cin >> v)
    ring.push(v);
  if (const char *s = std::getenv("SLOT"))
    i = std::strtol(s, nullptr, 10);
  std::cout << ring.at(i) << '\n';
}

// 89: stream parsing with a check
void parse_line() {
  std::string line;
  if (!std::getline(std::cin, line))
    return;
  std::istringstream in(line);
  int count = 0;
  if (!(in >> count) || count < 0 || count > 16)
    return;
  int slots[16] = {0};
  for (int i = 0; i < count; ++i)
    slots[i] = i;
  std::cout << slots[0] << '\n';
}

// 90: a file name from a fixed set
void open_theme() {
  std::string theme;
  std::cin >> theme;
  static const std::map<std::string, std::string> files = {{"dark", "dark.css"},
                                                          {"light", "light.css"}};
  auto it = files.find(theme);
  if (it == files.end())
    return;
  std::ifstream in(it->second);
  std::string first;
  std::getline(in, first);
  std::cout << first << '\n';
}

// 91: a path without separators
void open_note() {
  std::string name;
  std::cin >> name;
  if (name.empty() || name.find('/') != std::string::npos || name.find("..") != std::string::npos)
    return;
  std::ifstream in("notes/" + name);
  std::cout << in.good() << '\n';
}

// 92: a length limited copy from a string
void fixed_copy() {
  std::string word;
  std::cin >> word;
  char out[16];
  std::size_t n = std::min(word.size(), sizeof out - 1);
  std::memcpy(out, word.data(), n);
  out[n] = '\0';
  std::puts(out);
}

// 93: sum in a wider type, average with a guard
void mean() {
  std::vector<int> v;
  int x;
  while (std::cin >> x && v.size() < 100000)
    v.push_back(x);
  if (v.empty())
    return;
  long long total = 0;
  for (int item : v)
    total += item;
  std::cout << total / static_cast<long long>(v.size()) << '\n';
}

int main() {
  volume();
  stars();
  squares();
  lookup({"a", "b"});
  pick({1, 2, 3});
  connect_to();
  use_matrix();
  use_ring();
  parse_line();
  open_theme();
  open_note();
  fixed_copy();
  mean();
  return 0;
}
