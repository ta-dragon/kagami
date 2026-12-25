/* KAGAMI fuzz seed — structs, enums, typedefs, unions, bitfields,
 * function pointers, pointer arithmetic, sizeof, casts. */

typedef unsigned long ulong_t;
typedef int (*binop_t)(int, int);
typedef struct Node Node;

struct Node {
  int value;
  Node *next;
};

struct Pair {
  int key;
  char *name;
};

union Bits {
  unsigned int u;
  struct {
    unsigned int lo : 4;
    unsigned int hi : 4;
    unsigned int rest : 24;
  } fields;
};

enum Color { RED = 1, GREEN = 2, BLUE = 4, MASK = RED | GREEN | BLUE };

static ulong_t table[16] = {0};

int add(int a, int b) { return a + b; }

int apply(binop_t op, int x, int y) { return op(x, y); }

ulong_t hash(const char *s) {
  ulong_t h = 5381;
  for (; *s; ++s)
    h = h * 33 + (ulong_t)(unsigned char)*s;
  return h;
}

int node_sum(const Node *n) {
  int total = 0;
  const Node *cur = n;
  while (cur) {
    total += cur->value;
    cur = cur->next;
  }
  return total;
}

double scale(double v, int n) {
  double r = v;
  for (int i = 0; i < n; ++i)
    r *= 1.5;
  return r;
}

int pick_color(int seed) {
  switch (seed & MASK) {
  case 1:
    return RED;
  case 2:
  case 4:
    return GREEN;
  case 6:
    return BLUE;
  default:
    return 0;
  }
}

int main(void) {
  struct Node a = {1, 0};
  struct Node b = {2, &a};
  union Bits bits;
  bits.u = 0;
  bits.fields.lo = 3;
  bits.fields.hi = 5;
  int (*op)(int, int) = add;
  int r = node_sum(&b) + apply(op, 2, 3);
  ulong_t h = hash("kagami");
  double d = scale((double)r, bits.fields.lo);
  return (int)(d + h) + pick_color(r);
}