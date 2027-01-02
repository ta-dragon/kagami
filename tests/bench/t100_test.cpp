// T-100: code that runs without being named (destructors, virtual calls) and
// values that travel through containers and globals. Each report has a correct
// twin that stays silent. The standard classes are declared here, so that the
// cases parse the same way everywhere.
#include "review/support.h"

#define DECLS                                                                                      \
  "extern \"C\" { char* strcpy(char*, const char*); void* memset(void*, int, "                     \
  "unsigned long long); void use(int); void touch(void); }\n"
#define STD                                                                                        \
  "namespace std {\n"                                                                              \
  "template<class T> struct vector { vector(); void push_back(const T&); T& operator[](int);\n"    \
  "  T& back(); T& at(int); T* begin(); T* end(); void clear(); int size() const;\n"               \
  "  template<class I> void assign(I, I); };\n"                                                    \
  "template<class K, class V> struct map { map(); V& operator[](const K&); };\n"                   \
  "template<class T> struct basic_string { basic_string(); ~basic_string(); };\n"                  \
  "template<class M> struct lock_guard { explicit lock_guard(M&); ~lock_guard(); };\n"             \
  "}\n"
#define FILLED "char text[100]; memset(text, 'A', 99); text[99] = 0;"
#define SHAPES                                                                                     \
  "struct Base { virtual void take(char* s) = 0; virtual ~Base() {} };\n"                          \
  "struct Short : Base { void take(char* s) override { char d[50]; strcpy(d, s); } };\n"           \
  "struct Wide : Base { void take(char* s) override { char d[200]; strcpy(d, s); } };\n"
#define NUL "FORWARD_NULL|DEREF_AFTER_NULL|NULL_RETURNS"
#define OVER "FORWARD_BUFFER_OVERFLOW|BACKWARD_BUFFER_OVERFLOW|ALLOC_SIZE_MISMATCH"

KAGAMI_REVIEW_CASES(
    T100,
    // --- destructors of local objects run when the function is left ---
    Case{"destructor_deletes_again", "cpp", "DOUBLE_FREE", true,
         "struct Owner { int* p; Owner(int* q) : p(q) {} ~Owner() { delete p; } };\n"
         "void f(){ int* q = new int(3); Owner o(q); delete q; }"},
    Case{"destructor_deletes_once", "cpp", "DOUBLE_FREE|USE_AFTER_FREE", false,
         "struct Owner { int* p; Owner(int* q) : p(q) {} ~Owner() { delete p; } };\n"
         "void f(){ int* q = new int(3); Owner o(q); *q = 4; }"},
    Case{"destructor_of_null_member", "cpp", NUL, true,
         DECLS "struct Lazy { int* p; Lazy() : p(nullptr) {} ~Lazy() { *p = 0; } };\n"
               "void f(){ Lazy l; touch(); }"},
    Case{"left_before_declaration", "cpp", "DOUBLE_FREE", false,
         "struct Owner { int* p; Owner(int* q) : p(q) {} ~Owner() { delete p; } };\n"
         "void f(int x){ int* q = new int(3); if (x) { delete q; return; } Owner o(q); }"},
    Case{"object_returned_to_caller", "cpp", "DOUBLE_FREE|USE_AFTER_FREE", false,
         "struct Buf { int* d; Buf() { d = new int(1); } ~Buf() { delete d; } };\n"
         "Buf make(){ Buf b; return b; }\n"
         "int f(){ Buf b = make(); return b.d ? *b.d : 0; }"},
    Case{"destructor_in_namespace", "cpp", OVER, true,
         DECLS "namespace n {\nstruct Keep { char* s; Keep(char* t); ~Keep(); };\n"
               "Keep::Keep(char* t) : s(t) {}\n"
               "Keep::~Keep() { char d[50]; strcpy(d, s); }\n"
               "void f(){ " FILLED " Keep* k = new Keep(text); delete k; }\n}"},
    // --- a virtual call on an object of known class ---
    Case{"virtual_of_new_object", "cpp", OVER, true,
         DECLS SHAPES "void f(){ " FILLED " Base* b = new Short; b->take(text); delete b; }"},
    Case{"virtual_of_other_class", "cpp", OVER, false,
         DECLS SHAPES "void f(){ " FILLED " Base* b = new Wide; b->take(text); delete b; }"},
    Case{"virtual_of_temporary", "cpp", OVER, true,
         DECLS SHAPES "void f(){ " FILLED " Base&& b = Short(); b.take(text); }"},
    Case{"virtual_of_local_through_pointer", "cpp", OVER, true,
         DECLS SHAPES "void f(){ " FILLED " Short s; Base* b = &s; b->take(text); }"},
    Case{"virtual_of_unknown_object", "cpp", OVER, false,
         DECLS SHAPES "void f(Base* b){ " FILLED " b->take(text); }"},
    Case{"reference_is_not_its_static_class", "cpp", OVER, false,
         DECLS "struct Base { virtual void take(char* s) { char d[50]; strcpy(d, s); } };\n"
               "struct Wide : Base { void take(char* s) override {} };\n"
               "void f(){ " FILLED " Wide w; Base& b = w; b.take(text); }"},
    // --- values through standard containers ---
    Case{"null_through_vector", "cpp", NUL, true,
         STD "static void sink(std::vector<int*> v){ *v[1] = 1; }\n"
             "void f(){ int* p = nullptr; std::vector<int*> v; v.push_back(p); v.push_back(p);\n"
             "  sink(v); }"},
    Case{"vector_of_two_values", "cpp", NUL, false,
         STD "static int x;\nstatic void sink(std::vector<int*> v){ *v[1] = 1; }\n"
             "void f(){ int* p = nullptr; std::vector<int*> v; v.push_back(p); v.push_back(&x);\n"
             "  sink(v); }"},
    Case{"vector_cleared", "cpp", NUL, false,
         STD "void f(){ std::vector<int*> v; v.push_back(nullptr); v.clear(); *v.back() = 1; }"},
    Case{"vector_written_through_iterator", "cpp", NUL, false,
         STD "static int x;\nvoid f(){ std::vector<int*> v; v.push_back(nullptr);\n"
             "  *v.begin() = &x; *v[0] = 1; }"},
    // A method that returns an element may be written through.
    Case{"element_written_through_back", "cpp", NUL, false,
         STD "void f(int* q){ std::vector<int*> v; v.push_back(nullptr); v.back() = q; *v.back() = "
             "1; }"},
    Case{"element_written_through_at", "cpp", NUL, false,
         STD
         "void f(int* q){ std::vector<int*> v; v.push_back(nullptr); v.at(0) = q; *v[0] = 1; }"},
    Case{"null_read_with_back", "cpp", NUL, true,
         STD "void f(){ std::vector<int*> v; v.push_back(nullptr); *v.back() = 1; }"},
    Case{"elements_written_by_a_range_loop", "cpp", NUL, false,
         STD "static void fill(std::vector<int*>& w, int* q){ for (auto& e : w) e = q; }\n"
             "void f(int* q){ std::vector<int*> v; v.push_back(nullptr); fill(v, q); *v[0] = 1; }"},
    Case{"range_assigned", "cpp", OVER, false,
         STD "int f(){ char x[2] = {1, 0}; char* a[2] = {x, x}; std::vector<char*> v;\n"
             "v.assign(a, a + 2); return v[0][0]; }"},
    Case{"changed_element_then_another", "cpp", NUL, false,
         STD "void change(int**); void f(int* q){ std::vector<int*> v; v.push_back(q);\n"
             "change(&v[0]); v.push_back(nullptr); *v[0] = 1; }"},
    // A map makes the element of a key it does not have.
    Case{"key_a_map_may_not_have", "cpp", "DEAD_ERROR_CHECK|TAUTOLOGICAL_EXPR|DEAD_CODE", false,
         STD
         "static int x;\nint f(int k){ std::map<int, int*> m; m[0] = &x; if (!m[k]) m[k] = &x;\n"
         "if (m[1]) return 2; return 0; }"},
    Case{"null_of_one_key", "cpp", NUL, true,
         STD "static int x;\nint f(){ std::map<int, int*> m; m[0] = &x; m[2] = nullptr; return "
             "*m[2]; }"},
    Case{"reference_written", "cpp", "UNUSED_VARIABLE", false,
         "void f(int* p){ int& r = *p; r = 1; }"},
    Case{"reference_unused", "cpp", "UNUSED_VARIABLE", true, "void f(int* p){ int& r = *p; }"},
    Case{"zero_through_map", "cpp", "DIV_BY_ZERO", true,
         STD "static int sink(std::map<int, int>& m){ return 100 / m[1]; }\n"
             "int f(){ std::map<int, int> m; m[0] = 0; m[1] = 0; return sink(m); }"},
    Case{"map_of_two_values", "cpp", "DIV_BY_ZERO", false,
         STD "int f(){ std::map<int, int> m; m[0] = 0; m[1] = 5; return 100 / m[1]; }"},
    // --- a copy of plain data holds what the original held ---
    Case{"struct_passed_by_value", "cpp", OVER, true,
         DECLS "namespace n {\nstruct Box { char* s; };\n"
               "static void sink(Box b){ char d[50]; strcpy(d, b.s); }\n"
               "void f(){ " FILLED " Box b; b.s = text; sink(b); }\n}"},
    Case{"struct_copy_keeps_the_old_member", "cpp", OVER, false,
         DECLS "struct Box { char* s; };\nstatic char small[4];\n"
               "void f(){ " FILLED " Box b; b.s = small; Box c = b; b.s = text;\n"
               "  char d[50]; strcpy(d, c.s); }"},
    Case{"text_after_struct_copy", "cpp", OVER, true,
         DECLS "struct Box { char* s; };\n"
               "void f(){ " FILLED " Box b; b.s = text; Box c = b; char d[50]; strcpy(d, text); }"},
    // --- an address kept in a global says nothing new about the text ---
    Case{"text_after_global_store", "cpp", OVER, true,
         DECLS "char* kept;\nstatic void sink(){ char d[50]; strcpy(d, kept); }\n"
               "void f(){ static char text[100]; memset(text, 'A', 99); text[99] = 0;\n"
               "  kept = text; sink(); }"},
    Case{"short_text_after_global_store", "cpp", OVER, false,
         DECLS "char* kept;\nstatic void sink(){ char d[50]; strcpy(d, kept); }\n"
               "void f(){ static char text[100]; memset(text, 'A', 9); text[9] = 0;\n"
               "  kept = text; sink(); }"},
    // --- an object declared for its constructor and destructor is used ---
    Case{"guard_is_used", "cpp", "UNUSED_VARIABLE", false,
         STD "struct Mutex {}; extern Mutex m; void f(){ std::lock_guard<Mutex> hold(m); }"},
    Case{"own_class_is_used", "cpp", "UNUSED_VARIABLE", false,
         DECLS "struct Timer { Timer(); ~Timer(); }; void f(){ Timer t; touch(); }"},
    Case{"unused_string", "cpp", "UNUSED_VARIABLE", true,
         STD "void f(){ std::basic_string<char> s; }"},
    Case{"unused_number", "cpp", "UNUSED_VARIABLE", true, "void f(){ int n = 3; }"},
    // --- the address of an element of a freed block ---
    Case{"element_of_freed_block", "c", "USE_AFTER_FREE", true,
         "void *malloc(unsigned long long); void free(void *); void look(const int *);\n"
         "void f(void){ int *p = malloc(40); if (!p) return; p[0] = 1; free(p); look(&p[0]); }"},
    Case{"element_before_the_free", "c", "USE_AFTER_FREE", false,
         "void *malloc(unsigned long long); void free(void *); void look(const int *);\n"
         "void f(void){ int *p = malloc(40); if (!p) return; p[0] = 1; look(&p[0]); free(p); }"},
    // --- the wide-character openers are openers ---
    Case{"wide_open_unchecked", "c", NUL, true,
         "typedef struct F F; F *_wfopen(const int *, const int *); int fclose(F *);\n"
         "void f(void){ F *s = _wfopen(0, 0); fclose(s); }"},
    Case{"wide_open_checked", "c", "NULL_RETURNS|FORWARD_NULL|RESOURCE_LEAK", false,
         "typedef struct F F; F *_wfopen(const int *, const int *); int fclose(F *);\n"
         "void f(void){ F *s = _wfopen(0, 0); if (s) fclose(s); }"},
    // --- results that carry the failure ---
    Case{"wide_character_put_compared_with_zero", "c", "WRONG_RETURN_CHECK", true,
         "unsigned short putwc(unsigned short, void *); extern void *out; void use(int);\n"
         "void f(void){ if (putwc(65, out) == 0) use(1); }"},
    Case{"wide_character_put_compared_with_eof", "c", "WRONG_RETURN_CHECK", false,
         "unsigned short putwc(unsigned short, void *); extern void *out; void use(int);\n"
         "void f(void){ if (putwc(65, out) == 0xffff) use(1); }"},
    Case{"handle_thrown_away", "c", "UNCHECKED_RETURN", true,
         "void *CreateNamedPipeA(const char *, int, int, int, int, int, int, void *);\n"
         "void f(void){ CreateNamedPipeA(\"p\", 1, 0, 1, 0, 0, 0, 0); }"},
    Case{"mutex_only_to_see_whether_it_exists", "c", "UNCHECKED_RETURN", false,
         "void *CreateMutexA(void *, int, const char *); unsigned long GetLastError(void);\n"
         "int f(void){ CreateMutexA(0, 1, \"one\"); return GetLastError() == 183; }"});
