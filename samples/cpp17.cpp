// KAGAMI Phase 0 sample: C++17.
// Covers: namespace, struct, enum class, virtual/abstract class,
// inheritance, constructor with mem-init list, = default, template.

namespace geo {

struct Point {
  double x;
  double y;
};

enum class Color { Red = 1, Green = 2, Blue = 4 };

class Shape {
 public:
  virtual ~Shape() = default;
  virtual double area() const = 0;
  Point center;
};

struct Circle : Shape {
  double radius;
  Circle(double r) : radius(r) {}
  double area() const override { return 3.14159 * radius * radius; }
};

template <typename T>
T mymax(T a, T b) {
  return a > b ? a : b;
}

}  // namespace geo

int main() {
  geo::Point p{1.0, 2.0};
  geo::Circle c(2.0);
  double a = c.area();
  auto m = geo::mymax(1, 2);
  geo::Color col = geo::Color::Red;
  (void)p;
  (void)a;
  (void)m;
  (void)col;
  return 0;
}