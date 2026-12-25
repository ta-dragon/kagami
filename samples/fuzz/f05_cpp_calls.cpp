/* KAGAMI fuzz seed — C++ member calls / casts / templates.
 * (Regression seed: member-call lowering used to crash on the
 * <bound member function type> size query — see docs/impl/0001.) */

template <typename T>
T kmax(T a, T b) {
  return a > b ? a : b;
}

template <typename T>
struct Box {
  T value;
  T get() const { return value; }
};

class Counter {
public:
  Counter() : count_(0) {}
  int inc() { return ++count_; }
  int inc_by(int n) { return count_ += n; }
  int value() const { return count_; }

private:
  int count_;
};

class Widget {
public:
  virtual int id() const { return 1; }
  virtual ~Widget() = default;
};

class Button : public Widget {
public:
  int id() const override { return 2; }
  void press() { hits_++; }

private:
  int hits_ = 0;
};

int drive(Counter &c, Widget &w) {
  int a = c.inc();
  int b = c.inc_by(10);
  int v = c.value();
  int id = w.id();
  return a + b + v + id;
}

int casts(double d, int i) {
  int a = static_cast<int>(d);
  int b = (int)d;
  auto c = kmax(i, a);
  auto e = kmax<double>(d, 2.5);
  const int ci = i;
  int *pc = const_cast<int *>(&ci);
  return a + b + c + (int)e + *pc;
}

int main() {
  Counter c;
  Button b;
  Box<int> box{42};
  int r = drive(c, b) + box.get() + casts(3.7, 5);
  b.press();
  b.press();
  return r;
}