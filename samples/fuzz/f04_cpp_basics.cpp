/* KAGAMI fuzz seed — C++ basics: namespace, class, ctor mem-init,
 * virtual/override, inheritance, enum class, references, const. */

namespace geo {

enum class ShapeKind { Point = 1, Circle = 2, Rect = 4 };

struct Point {
  double x;
  double y;
};

class Shape {
public:
  explicit Shape(ShapeKind k) : kind_(k) {}
  virtual ~Shape() = default;
  virtual double area() const = 0;
  ShapeKind kind() const { return kind_; }

protected:
  ShapeKind kind_;
};

class Circle : public Shape {
public:
  Circle(double r) : Shape(ShapeKind::Circle), radius_(r) {}
  double area() const override { return 3.14159265358979 * radius_ * radius_; }
  double radius() const { return radius_; }

private:
  double radius_;
};

class Rect : public Shape {
  Rect(double w, double h) : Shape(ShapeKind::Rect), w_(w), h_(h) {}
  double area() const override { return w_ * h_; }

private:
  double w_, h_;
};

double total_area(const Shape *s) { return s ? s->area() : 0.0; }

} // namespace geo

using geo::Shape;
using geo::ShapeKind;

double refsum(double &a, double &b) {
  a += b;
  return a;
}

int main() {
  geo::Point p{1.0, 2.0};
  geo::Circle c(2.0);
  geo::Rect r(3.0, 4.0);

  Shape *shapes[3] = {&c, &r, nullptr};
  double total = 0.0;
  for (auto *s : shapes)
    total += geo::total_area(s);

  auto kind = static_cast<int>(c.kind());
  double sum = refsum(p.x, p.y);
  return static_cast<int>(total) + kind + (int)sum;
}