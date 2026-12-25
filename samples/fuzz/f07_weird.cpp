/* KAGAMI fuzz seed — weird corners: empty bodies, dangling else,
 * empty switch, label/goto, nested ternaries, comma statements. */

int empty1() { return 0; }

int empty2() {}

int empty_block() {
  {
  }
  return 0;
}

int dangling(int a, int b) {
  int r = 0;
  if (a)
    if (b)
      r = 1;
  else
    r = 2;
  /* the else binds to the inner if */
  return r;
}

int empty_switch(int n) {
  switch (n) {
  case 0:
  case 1:
  case 2:
  /* all fallthrough to default */
  default:
    break;
  }
  return n;
}

int ternary_nest(int a, int b, int c) {
  return a > b ? (b > c ? a : b) : (a > c ? a : c);
}

int labels(int n) {
  int s = 0;
  if (n < 0)
    goto neg;
  s += 1;
  if (n == 0)
    goto zero;
  s += 2;
  goto done;
zero:
  s += 20;
done:
  return s;
neg:
  s -= 5;
  goto done;
}

struct Deep {
  struct Inner {
    struct Innermost {
      int v;
    } in;
    int w;
  } dp;
  int top;
};

int deep_access(struct Deep *d) {
  return d->dp.in.v + d->dp.w + d->top;
}

int comma_heavy(int n) {
  int a = 0, b = 0, c = 0;
  a = (b = n, c = b + 1, a = b + c, a);
  for (int i = 0, j = n; i < j; ++i, --j)
    a += i;
  return a + b + c;
}

int main() {
  empty1();
  empty2();
  empty_block();
  struct Deep d{};
  d.dp.in.v = 1;
  return dangling(1, 0) + empty_switch(9) + ternary_nest(3, 2, 1) +
         labels(-1) + deep_access(&d) + comma_heavy(4);
}