// T-101: reads past the end of the input. Every pattern has the defective code
// and correct code that looks like it.
#include "review/support.h"

#define OVER "FORWARD_BUFFER_OVERFLOW"
// The shape of a captured-length macro.
#define PACKET                                                                                     \
  "struct nd { const unsigned char* snapend; }; extern void use(int);\n"                           \
  "#define TTEST2(var,l) ((unsigned long)nd->snapend - (l) <= (unsigned long)nd->snapend && \\\n"  \
  "  (unsigned long)&(var) <= (unsigned long)nd->snapend - (l))\n"                                 \
  "#define TCHECK2(var,l) if (!TTEST2(var,l)) goto trunc\n"

// A check says a variable counts the bytes; a test of it says how many.
KAGAMI_REVIEW_CASES(
    T101Counted,
    Case{"test_too_small", "c", OVER, true,
         PACKET "void f(struct nd* nd, const unsigned char* data, int len, int type){\n"
                "  TCHECK2(*data, len);\n"
                "  if (type == 1) { if (len < 20) return; use(data[16]); use(data[31]); }\n"
                "  trunc: return; }"},
    Case{"test_large_enough", "c", OVER, false,
         PACKET "void f(struct nd* nd, const unsigned char* data, int len, int type){\n"
                "  TCHECK2(*data, len);\n"
                "  if (type == 1) { if (len < 32) return; use(data[16]); use(data[31]); }\n"
                "  trunc: return; }"},
    // Nothing is said of the count: the protocol may give it.
    Case{"count_never_tested", "c", OVER, false,
         PACKET "void f(struct nd* nd, const unsigned char* data, int len){\n"
                "  TCHECK2(*data, len); use(data[31]); trunc: return; }"},
    // A constant check before is not a test of the count.
    Case{"constant_check_only", "c", OVER, false,
         PACKET "void f(struct nd* nd, const unsigned char* data, int len){\n"
                "  TCHECK2(*data, 4); TCHECK2(*data, len); use(data[9]); trunc: return; }"},
    Case{"added_to_pointer", "c", OVER, true,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* end, unsigned size){\n"
         "  if (p + size > end) return; if (size < 2) return; use(p[3]); }"},
    Case{"added_to_pointer_checked", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* end, unsigned size){\n"
         "  if (p + size > end) return; if (size < 4) return; use(p[3]); }"},
    Case{"pointer_and_count_move", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* end, unsigned size){\n"
         "  if (p + size > end) return; if (size < 8) return; p += 4; size -= 4;\n"
         "  if (size < 4) return; use(p[3]); }"});

// Read first, checked afterwards.
KAGAMI_REVIEW_CASES(
    T101CheckedLate,
    Case{"read_before_end_check", "c", OVER, true,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  int v = p[3]; if (ep - p < 4) return; use(v); }"},
    Case{"checked_then_read", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  if (ep - p < 4) return; use(p[3]); }"},
    Case{"read_before_length_check", "c", OVER, true,
         "extern void use(int);\n"
         "void f(const unsigned char* p, unsigned length){\n"
         "  int v = p[1]; if (length < 2) return; use(v); }"},
    // Which length it is, after the caller saw to the header.
    Case{"length_dispatch", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, unsigned length){\n"
         "  int v = p[2]; if (length != 8 && length != 10) return; use(v); }"},
    // The body runs before the condition is looked at.
    Case{"loop_condition", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* end){\n"
         "  do { use(p[1]); } while (end - p >= 4 && *++p); }"},
    // The whole table was checked before an entry was picked from it.
    Case{"entry_of_a_checked_table", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* base, const unsigned char* ep, int n, int i){\n"
         "  if (ep - base < n * 2) return; const unsigned char* t = base + 2 * i;\n"
         "  int v = t[1]; if (ep - t < 4) return; use(v + t[3]); }"},
    // The caller says there is a byte: `while (p < ep)`.
    Case{"first_byte_trusted", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  int v = p[0]; if (ep - p < 4) return; use(v + p[3]); }"},
    // The check is of the next record, not of the one read.
    Case{"check_of_what_follows", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  int v = p[1]; p += 2; if (ep - p < 4) return; use(v + p[3]); }"},
    Case{
        "check_in_the_caller", "c", OVER, false,
        "extern void use(int);\n"
        "static void g(const unsigned char* p){ use(p[3]); }\n"
        "void f(const unsigned char* p, const unsigned char* ep){ if (ep - p < 4) return; g(p); }"},
    Case{"check_in_a_macro", "c", OVER, false,
         PACKET "void f(struct nd* nd, const unsigned char* p){\n"
                "  TCHECK2(*p, 4); use(p[3]); trunc: return; }"},
    // The variable part is tested; the fixed header is the caller's business.
    Case{"variable_part_checked", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  int n = 4 + p[2]; if (ep < p + n) return; use(p[3]); }"},
    Case{"loop_checks_next", "c", OVER, false,
         "extern void use(int);\n"
         "void f(const unsigned char* p, const unsigned char* ep){\n"
         "  do { use(p[1]); p += 2; } while (p + 2 <= ep); }"});

#define IN "extern void use(int); extern int isblank(int);\n"

// The loop may have stopped because there is no byte left.
KAGAMI_REVIEW_CASES(
    T101AfterLoop,
    Case{"read_after_bounded_scan", "c", OVER, true,
         IN "void f(const unsigned char* data, const unsigned char* data_end){\n"
            "  while (data <= data_end && !isblank(*data)) data++;\n"
            "  if (*data == '>') use(1); }"},
    Case{"tested_after_scan", "c", OVER, false,
         IN "void f(const unsigned char* data, const unsigned char* data_end){\n"
            "  while (data <= data_end && !isblank(*data)) data++;\n"
            "  if (data <= data_end && *data == '>') use(1); }"},
    Case{"returns_at_end", "c", OVER, false,
         IN "void f(const unsigned char* p, const unsigned char* end){\n"
            "  while (p < end && *p != 10) p++;\n"
            "  if (p == end) return; use(*p); }"},
    Case{"conditional_on_the_end", "c", OVER, false,
         IN "int f(const unsigned char* p, const unsigned char* end){\n"
            "  while (p < end && *p != 10) p++;\n"
            "  return p < end ? *p : 0; }"},
    Case{"indexed", "c", OVER, true,
         IN "int f(const unsigned char* buf, const unsigned char* max){ unsigned i = 0;\n"
            "  while (buf + i < max && buf[i] != 11) i++;\n"
            "  if (buf[i] != 11) return 0; return 1; }"},
    Case{"indexed_tested", "c", OVER, false,
         IN "int f(const unsigned char* buf, const unsigned char* max){ unsigned i = 0;\n"
            "  while (buf + i < max && buf[i] != 11) i++;\n"
            "  if (buf + i >= max) return 0; return buf[i]; }"},
    Case{"for_loop", "c", OVER, true,
         IN "void f(const unsigned char* p, const unsigned char* end){\n"
            "  for (; p < end && *p == ' '; p++) ;\n"
            "  use(*p); }"},
    Case{"stepped_back", "c", OVER, false,
         IN "void f(const unsigned char* p, const unsigned char* end){\n"
            "  while (p < end && *p == ' ') p++;\n"
            "  p--; use(*p); }"},
    Case{"checked_by_a_macro", "c", OVER, false,
         IN PACKET "void f(struct nd* nd, const unsigned char* p, const unsigned char* end){\n"
                   "  while (p < end && *p == ' ') p++;\n"
                   "  TCHECK2(*p, 1); use(*p); trunc: return; }"},
    // A string of `char` ends with a NUL that may be read.
    Case{"character_string", "c", OVER, false,
         IN "void f(const char* p, const char* end){\n"
            "  while (p < end && *p == ' ') p++;\n"
            "  if (*p == '-') use(1); }"},
    // A mark found before is not the end of the buffer.
    Case{"bounded_by_a_mark", "c", OVER, false,
         IN "void f(const unsigned char* p, const unsigned char* colon){\n"
            "  while (p < colon && *p == ' ') p++;\n"
            "  use(*p); }"},
    Case{"previous_byte", "c", OVER, false,
         IN "void f(const unsigned char* p, const unsigned char* end){\n"
            "  while (p < end && *p != 10) p++;\n"
            "  use(p[-1]); }"});
