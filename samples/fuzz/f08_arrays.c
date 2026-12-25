/* KAGAMI fuzz seed — arrays: multi-dim, initializers, pointer
 * arithmetic, array params, typedef'd arrays, string arrays. */

typedef int Vec4[4];
typedef int Matrix[3][3];

int vec_dot(Vec4 a, Vec4 b) {
  int s = 0;
  for (int i = 0; i < 4; ++i)
    s += a[i] * b[i];
  return s;
}

int mat_mul_vec(const Matrix m, const Vec4 v, Vec4 out) {
  for (int i = 0; i < 3; ++i) {
    int s = 0;
    for (int j = 0; j < 4; ++j)
      s += m[i][j % 3] * v[j];
    out[i] = s;
  }
  return out[0];
}

int ptr_walk(int *base, int n) {
  int *p = base;
  int s = 0;
  while (p < base + n) {
    s += *p;
    p += 2;
  }
  return s;
}

int flatten(int a[2][3]) {
  int s = 0;
  for (int i = 0; i < 2; ++i)
    for (int j = 0; j < 3; ++j)
      s += a[i][j] * (i + j);
  return s;
}

int main(void) {
  Vec4 v1 = {1, 2, 3, 4};
  Vec4 v2 = {5, 6, 7, 8};
  Matrix m = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
  Vec4 out;
  int arr[6] = {10, 20, 30, 40, 50, 60};
  const char *names[2] = {"kagami", "mirror"};

  int r = vec_dot(v1, v2);
  r += mat_mul_vec(m, v1, out);
  r += ptr_walk(arr, 6);
  r += flatten(m);
  r += (int)sizeof(v1) / sizeof(v1[0]);
  r += names[0][0] + names[1][7];
  return r;
}