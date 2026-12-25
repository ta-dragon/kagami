/* KAGAMI fuzz seed — control flow: while/do/for/switch fallthrough,
 * goto/label spaghetti, break/continue, nested blocks. */

int classify(int n);

int loops(int n) {
  int acc = 0;
  int i = 0;

  while (i < n) {
    if (i % 3 == 0)
      acc += i;
    else if (i % 3 == 1)
      acc -= i;
    else
      continue;
    ++i;
  }

  do {
    acc ^= i;
    i = i >> 1;
  } while (i > 1);

  for (int j = 0; j < n; ++j) {
    if (j > 10)
      break;
    acc += classify(j);
  }

  return acc;
}

int classify(int n) {
  switch (n) {
  case 0:
    /* fallthrough */
  case 1:
    return 10;
  case 2:
    return 20;
  case 3:
  case 4:
  case 5:
    return 30;
  case 6:
    /* empty fallthrough */
  case 7:
    return 40;
  default:
    return 50;
  }
}

int goto_spaghetti(int n) {
  int state = 0;
  goto start;

start:
  state += 1;
  if (n > 0)
    goto middle;
  goto end;

middle:
  state += 10;
  while (state < 100) {
    state += 7;
    if (state > 50)
      goto end;
  }
  state *= 2;

end:
  return state;
}

int nested(int n) {
  int r = 0;
  for (int i = 0; i < n; ++i) {
    for (int j = 0; j < n; ++j) {
      if ((i + j) % 2 == 0)
        continue;
      {
        int k = 0;
        while (k < 4) {
          if (k == 2)
            break;
          r += i * j + k;
          ++k;
        }
      }
    }
  }
  return r;
}

int main(void) { return loops(20) + classify(3) + goto_spaghetti(5) + nested(4); }