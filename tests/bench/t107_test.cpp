// T-107: input from readers of the program, and what is done with it. Each
// reported case has a corrected twin which stays silent.
#include "review/support.h"

#define TAINT "UNTRUSTED_COPY"

#define DECLS                                                                                      \
  "typedef unsigned char u8; typedef unsigned int u32; typedef unsigned short u16;\n"              \
  "typedef __SIZE_TYPE__ size_t; typedef struct Stream Stream; typedef struct FILE FILE;\n"        \
  "extern size_t fread(void *, size_t, size_t, FILE *);\n"                                         \
  "extern void *memcpy(void *, const void *, size_t);\n"                                           \
  "extern void use(int); int table[64]; u8 pixels[64];\n"

KAGAMI_REVIEW_CASES(
    T107Readers,
    // A function without a body which reads, by its name and declaration.
    Case{"value_of_a_stream", "c", TAINT, true,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "void f(Stream *s){ u32 n = read_u32(s); table[n] = 0; }"},
    Case{"value_of_a_stream_checked", "c", TAINT, false,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "void f(Stream *s){ u32 n = read_u32(s); if (n < 64) table[n] = 0; }"},
    Case{"value_by_order_of_bytes", "c", TAINT, true,
         DECLS "extern u16 avio_rb16(Stream *s);\n"
               "void f(Stream *s){ int n = avio_rb16(s); table[n] = 0; }"},
    Case{"few_bits_fit_the_table", "c", TAINT, false,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "void f(Stream *s){ int n = get_bits(s, 6); table[n] = 0; }"},
    Case{"bits_too_many_for_the_table", "c", TAINT, true,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "void f(Stream *s){ int n = get_bits(s, 7); table[n] = 0; }"},
    Case{"value_through_a_pointer", "c", TAINT, true,
         DECLS "extern int get_u32(Stream *s, u32 *out);\n"
               "void f(Stream *s){ u32 n; if (get_u32(s, &n)) return; table[n] = 0; }"},
    Case{"buffer_filled", "c", TAINT, true,
         DECLS "extern int stream_read(Stream *s, u8 *buf, int size);\n"
               "void f(Stream *s){ u8 b[2]; if (stream_read(s, b, 2) != 2) return;\n"
               "  unsigned n = b[0] | b[1] << 8; table[n] = 0; }"},
    Case{"record_filled", "c", TAINT, true,
         DECLS "struct head { u32 at; };\n"
               "extern int DoRead(FILE *f, void *buf, u32 n, u32 *got);\n"
               "void f(FILE *f){ struct head h; u32 got; if (!DoRead(f, &h, sizeof h, &got)) "
               "return;\n  table[h.at] = 0; }"},
    Case{"not_a_reader_by_name", "c", TAINT, false,
         DECLS "extern u32 width_of(Stream *s);\n"
               "void f(Stream *s){ u32 n = width_of(s); table[n] = 0; }"},
    Case{"a_getter_of_the_program", "c", TAINT, false,
         DECLS "struct cfg { u32 n; };\n"
               "extern u32 get_u32(const struct cfg *c);\n"
               "void f(const struct cfg *c){ u32 n = get_u32(c); table[n] = 0; }"});

KAGAMI_REVIEW_CASES(
    T107Bytes,
    // A wider number made of the bytes of a given buffer is input.
    Case{"four_bytes", "c", TAINT, true,
         DECLS "void f(const u8 *p){ u32 n = p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;\n"
               "  table[n] = 0; }"},
    Case{"four_bytes_checked", "c", TAINT, false,
         DECLS "void f(const u8 *p){ u32 n = p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;\n"
               "  if (n >= 64) return; table[n] = 0; }"},
    Case{"two_bytes_added", "c", TAINT, true,
         DECLS "void f(const u8 *p){ int n = (p[0] << 8) + p[1]; table[n] = 0; }"},
    Case{"two_bytes_masked", "c", TAINT, false,
         DECLS "void f(const u8 *p){ int n = (p[0] << 8) + p[1]; table[n & 63] = 0; }"},
    Case{"sum_of_two_bytes", "c", TAINT, false,
         DECLS "void f(const u8 *p){ int n = p[0] + p[1]; table[n] = 0; }"},
    Case{"through_a_cast", "c", TAINT, true,
         DECLS "void f(const u8 *p){ u32 n = *(const u32 *)(p + 4); table[n] = 0; }"},
    Case{"copied_out", "c", TAINT, true,
         DECLS "void f(const u8 *p){ u32 n; memcpy(&n, p, 4); table[n] = 0; }"},
    Case{"copied_out_of_words", "c", TAINT, false,
         DECLS "void f(const u32 *p){ u32 n; memcpy(&n, p, 4); table[n] = 0; }"},
    Case{"bytes_of_an_own_table", "c", TAINT, false,
         DECLS "static const u8 k[4] = {0, 0, 0, 1};\n"
               "void f(void){ int n = (k[2] << 8) | k[3]; table[n - 1] = 0; }"});

#define OFFSET                                                                                     \
  DECLS "void f(FILE *s){ u8 t[256]; u32 o; if (fread(t, 1, 256, s) != 256) return;\n"             \
        "  memcpy(&o, t, 4);\n"

KAGAMI_REVIEW_CASES(
    T107Offsets,
    // An offset from outside moves a pointer.
    Case{"added_then_read", "c", TAINT, true, OFFSET "  use(*(t + o)); }"},
    Case{"added_then_read_checked", "c", TAINT, false,
         OFFSET "  if (o >= 256) return; use(*(t + o)); }"},
    Case{"kept_in_a_pointer", "c", TAINT, true, OFFSET "  const u8 *q = t + o; use(*q); }"},
    Case{"address_of_element", "c", TAINT, true, OFFSET "  const u8 *q = &t[o]; use(*q); }"},
    Case{"advanced", "c", TAINT, true, OFFSET "  const u8 *q = t; q += o; use(*q); }"},
    Case{"source_of_a_copy", "c", TAINT, true,
         OFFSET "  u8 d[4]; memcpy(d, t + o, 4); use(d[0]); }"},
    Case{"pointer_compared_with_the_end", "c", TAINT, false,
         OFFSET "  const u8 *q = t + o; if (q >= t + 256 || q < t) return; use(*q); }"},
    Case{"offset_compared_with_the_rest", "c", TAINT, false,
         DECLS "void f(const u8 *p, const u8 *end){\n"
               "  u32 o = p[0] | p[1] << 8 | p[2] << 16 | (u32)p[3] << 24;\n"
               "  if (o >= end - p) return; use(*(p + o)); }"},
    Case{"offset_never_compared_of_known_input", "c", TAINT, true,
         DECLS "void f(FILE *s, const u8 *p){ u32 o; if (fread(&o, 4, 1, s) != 1) return;\n"
               "  use(*(p + o)); }"});

KAGAMI_REVIEW_CASES(
    T107Widths,
    // The limits of a narrow reader's value stay with it in memory.
    Case{"bits_kept_in_an_array", "c", TAINT, false,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "void f(Stream *s){ int at[3]; for (int i = 0; i < 3; i++) at[i] = get_bits(s, 3);\n"
               "  for (int i = 0; i < 3; i++) table[at[i]] = 0; }"},
    Case{"byte_member_checked", "c", TAINT, false,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "struct h { u8 kind; };\n"
               "void f(struct h *h, Stream *s){ h->kind = get_bits(s, 8);\n"
               "  if (h->kind < 64) table[h->kind] = 0; }"},
    Case{"byte_member_unchecked", "c", TAINT, true,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "struct h { u8 kind; };\n"
               "void f(struct h *h, Stream *s){ h->kind = get_bits(s, 8); table[h->kind] = 0; }"},
    // A constant moved up by a count from input is not zero; the count is.
    Case{"divided_by_a_shifted_constant", "c", "DIV_BY_ZERO", false,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "int f(Stream *s, int w){ int shift = get_bits(s, 2); return w / (128 << shift); }"},
    Case{"divided_by_the_count", "c", "DIV_BY_ZERO", true,
         DECLS "extern u32 get_bits(Stream *s, int n);\n"
               "int f(Stream *s, int w){ int shift = get_bits(s, 2); return w / shift; }"},
    Case{"few_bits_made_signed", "c", "BACKWARD_BUFFER_OVERFLOW", false,
         DECLS "extern u32 read_bits_int(Stream *s, int n);\n"
               "int f(Stream *s){ int id = read_bits_int(s, 4); if (id >= 16) return 0;\n"
               "  return table[id]; }"},
    Case{"all_bits_made_signed", "c", "BACKWARD_BUFFER_OVERFLOW", true,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "int f(Stream *s){ int id = read_u32(s); if (id >= 16) return 0;\n"
               "  return table[id]; }"});

#define BACK "BACKWARD_BUFFER_OVERFLOW"
#define FRONT "FORWARD_BUFFER_OVERFLOW"

KAGAMI_REVIEW_CASES(
    T107Signs,
    // An unsigned number from input may be negative once it is signed.
    Case{"read_then_signed", "c", BACK, true,
         DECLS "int f(FILE *s){ u32 v; if (fread(&v, 4, 1, s) != 1) return 0;\n"
               "  int id = v; if (id >= 64) return 0; return table[id]; }"},
    Case{"read_then_signed_checked", "c", BACK, false,
         DECLS "int f(FILE *s){ u32 v; if (fread(&v, 4, 1, s) != 1) return 0;\n"
               "  int id = v; if (id < 0 || id >= 64) return 0; return table[id]; }"},
    Case{"from_a_reader_with_a_body", "c", BACK, true,
         DECLS
         "static u32 word(const u8 *p){ return p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }\n"
         "int f(const u8 *p){ int id = word(p); if (id >= 64) return 0; return table[id]; }"},
    // A member filled by a reader of the program bounds a loop of another
    // function.
    Case{"member_from_own_reader", "c", FRONT, true,
         DECLS "struct h { u32 n; };\n"
               "static u32 word(const u8 *p){ return p[0] | p[1] << 8; }\n"
               "void head(struct h *h, const u8 *p){ h->n = word(p); }\n"
               "void all(struct h *h){ for (u32 i = 0; i < h->n; i++) table[i] = 0; }"},
    Case{"member_from_own_reader_checked", "c", FRONT, false,
         DECLS "struct h { u32 n; };\n"
               "static u32 word(const u8 *p){ return p[0] | p[1] << 8; }\n"
               "void head(struct h *h, const u8 *p){ h->n = word(p); if (h->n > 64) h->n = 64; }\n"
               "void all(struct h *h){ for (u32 i = 0; i < h->n; i++) table[i] = 0; }"});

KAGAMI_REVIEW_CASES(
    T107Guessed,
    // What only looks like input is evidence of where a number goes, not of how
    // often a loop runs, and a limit that looks like input still limits.
    Case{"loop_by_a_guess", "c", "UNTRUSTED_LOOP_BOUND", false,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "void f(Stream *s){ u32 n = read_u32(s); for (u32 i = 0; i < n; i++) use(i); }"},
    Case{"loop_by_input", "c", "UNTRUSTED_LOOP_BOUND", true,
         DECLS "void f(FILE *s){ u32 n; if (fread(&n, 4, 1, s) != 1) return;\n"
               "  for (u32 i = 0; i < n; i++) use(i); }"},
    Case{"index_below_a_guessed_limit", "c", TAINT, false,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "void f(Stream *s){ u32 size = read_u32(s), at = read_u32(s);\n"
               "  if (at >= size) return; table[at] = 0; }"},
    Case{"index_below_no_limit", "c", TAINT, true,
         DECLS "extern u32 read_u32(Stream *s);\n"
               "void f(Stream *s){ u32 at = read_u32(s); table[at] = 0; }"});

KAGAMI_REVIEW_CASES(
    T107Own,
    // What the unit puts into a buffer itself is no input when it is read back.
    Case{"bytes_of_a_queue", "c", TAINT, false,
         DECLS "struct q { u8 *buf; u32 used; };\n"
               "void put(struct q *q, u32 d){ q->buf[q->used++] = (u8)d; q->buf[q->used++] = "
               "(u8)(d >> 8); }\n"
               "void f(struct q *q, u32 i){ u32 d = q->buf[i++]; d += (u32)q->buf[i++] << 8; "
               "table[d] = 0; }"},
    Case{"bytes_of_a_given_buffer", "c", TAINT, true,
         DECLS "struct q { u8 *buf; u32 used; };\n"
               "void f(struct q *q, u32 i){ u32 d = q->buf[i++]; d += (u32)q->buf[i++] << 8; "
               "table[d] = 0; }"},
    Case{"first_byte_of_a_number", "c", "DEAD_ERROR_CHECK", false,
         DECLS
         "void f(void){ u32 endian = 1; if (*(unsigned char *)&endian) use(1); else use(2); }"});

KAGAMI_REVIEW_CASES(T107Counted,
                    // The number of bits given to a reader of the program bounds the member.
                    Case{"member_of_few_bits", "c", FRONT, false,
                         DECLS
                         "extern u32 get_bits(Stream *s, int n);\n"
                         "static u32 bits_log(Stream *s, int n){ return get_bits(s, n); }\n"
                         "struct h { u32 n; };\n"
                         "void head(struct h *h, Stream *s){ h->n = bits_log(s, 4); }\n"
                         "void all(struct h *h){ for (u32 i = 0; i < h->n; i++) table[i] = 0; }"},
                    Case{"member_of_many_bits", "c", FRONT, true,
                         DECLS
                         "extern u32 get_bits(Stream *s, int n);\n"
                         "static u32 bits_log(Stream *s, int n){ return get_bits(s, n); }\n"
                         "struct h { u32 n; };\n"
                         "void head(struct h *h, Stream *s){ h->n = bits_log(s, 12); }\n"
                         "void all(struct h *h){ for (u32 i = 0; i < h->n; i++) table[i] = 0; }"});
