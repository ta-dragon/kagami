# What KAGAMI knows about functions

## Functions of your project

A function whose body is analyzed needs no configuration. KAGAMI reads off the
body, also when the body is in another file of the project:

- allocation and release wrappers (`xmalloc`, `foo_destroy`), and wrappers of
  wrappers;
- functions that never return (`die`), and functions that return only when a
  condition holds (`assume(p)`);
- whether a returned pointer can be null. A function that returns null only
  under a condition on its own arguments (`if (!list) return NULL;`) is taken to
  answer what the caller asked: an untested result is reported only when most
  callers in the file do test it, or when the caller passes a constant that
  makes the result null;
- reference counting: a function that frees only when a counter it decrements
  says so (`unref`, `release`) is not taken to free anything.

## Functions known only by their declaration

A function with no body in the project and no entry below is taken to release
its argument when it is the release of an allocator declared in the same unit:
`void x_free(void *)` (also `(void *, const char *file, int line)`) next to an
`x_malloc`, `x_alloc`, `x_calloc`, `x_zalloc`, `x_realloc` or `x_strdup` that
returns a pointer. The name `…free` alone is not enough (`av_opt_free` releases
what a structure holds, not the structure), and neither is `void x_free(T *)`.
Only what may be a heap block is released: `&local` or an array is passed on as
to any function. `keep NAME` in the configuration turns this off.

The allocator of such a pair (`x_malloc(size)`, `x_calloc`, `x_zalloc`,
`x_strdup`, ...; not `x_realloc`) gives a block that has to be released: one
that is lost is a leak. Neither its size nor whether it can fail is taken from
the declaration.

## Functions without a body: the configuration file

```
kagami analyze src --models models.txt
```

`--models` can be given several times. One entry per line, `#` starts a comment:

```
alloc    NAME [FAMILY] [nonnull] [size=N] [count=N]
realloc  NAME [nonnull]
free     NAME [FAMILY] [arg=N]
freep    NAME [FAMILY] [arg=N]
noreturn NAME
nonnull  NAME
nullable NAME
takes    NAME
keep     NAME
```

| entry | meaning |
|---|---|
| `alloc` | the result is a new object; `nonnull`: never null; `size=N`, `count=N`: argument `N` (from 1) gives its size in bytes |
| `realloc` | `realloc(pointer, size)` |
| `free` | releases argument `N` (default 1) |
| `freep` | releases what argument `N` points at and stores null there |
| `noreturn` | does not return |
| `nonnull` / `nullable` | the result is never / may be null |
| `takes` | keeps or frees the objects passed to it, also through `const` parameters |
| `keep` | nothing is known; overrides the table below |

`FAMILY` says which release fits: `malloc` (default), `new`, `newarray`,
`file`, `pipe`, `descriptor`, `directory`.

Example:

```
alloc    pool_get  malloc nonnull size=1
free     pool_put  arg=2
noreturn fatal_error
```

A configured name applies only where the project has no body for it.

## The built-in library table

Applies, like the configuration, only to names without a body in the project.
The C library functions are modelled separately (`engine/models.cpp`).

| library | allocation | release |
|---|---|---|
| `x…` wrappers (never null) | `xmalloc`, `xzalloc`, `xcalloc`, `xstrdup`, `xstrndup`, `xmemdup`, `xrealloc` | `xfree` |
| GLib | `g_malloc*`, `g_try_malloc*`, `g_strdup*`, `g_strndup`, `g_memdup*`, `g_strconcat`, `g_strjoin*`, `g_build_*`, `g_realloc*` | `g_free`, `g_strfreev`, `g_error_free`, `g_clear_error`, `g_list_free`, `g_slist_free` |
| FFmpeg | `av_malloc*`, `av_mallocz*`, `av_calloc`, `av_strdup`, `av_memdup`, `av_frame_alloc`, `av_packet_alloc`, `avcodec_alloc_context3`, `avformat_alloc_context`, `sws_getContext`, `swr_alloc`, `av_realloc*` | `av_free`, `av_freep`, `av_frame_free`, `av_packet_free`, `avcodec_free_context`, `avformat_close_input`, `av_dict_free`, `swr_free`, `sws_freeContext` |
| OpenSSL | `OPENSSL_malloc`, `CRYPTO_*alloc`/`*dup`, `BN_*new`, `EVP_*_new`, `HMAC_CTX_new`, `X509*_new`, `SSL*_new`, `BIO_new*`, `RSA_new` and relatives | `OPENSSL_free`, `CRYPTO_free`, `BN_*free`, `EVP_MD_CTX_free`, `EVP_CIPHER_CTX_free`, `HMAC_CTX_free`, `ECDSA_SIG_free`, `DSA_SIG_free`, `X509_STORE_CTX_free`, `OCSP_REQUEST_free` |
| APR | `apr_palloc` and relatives: never null, owned by their pool | |
| libxml2, libcurl, SQLite, SDL, Python, Ruby, PHP | `xmlStrdup`, `xmlNewDoc`, `curl_easy_init`, `sqlite3_malloc`, `sqlite3_mprintf`, `SDL_malloc`, `PyMem_Malloc`, `ruby_xmalloc`, `emalloc` and relatives | the matching `…free` / `…cleanup` |
| X11, POSIX, Linux kernel | `XOpenDisplay`, `XCreateGC`, `CPU_ALLOC`, `kmalloc`, `kzalloc`, `vmalloc`, `kstrdup` and relatives | `XCloseDisplay`, `XFree`, `XFreeGC`, `CPU_FREE`, `kfree`, `vfree`, `kvfree` |

Do not return: `__assert*`, `g_assertion_message*`, `pthread_exit`, `thrd_exit`,
`siglongjmp`, `ExitProcess`, `ExitThread`, `__fortify_fail`, `lua_error`,
`luaL_error`, `rb_raise`, `rb_memerror`, `png_error`, `__builtin_trap`,
`__builtin_unreachable`.

`av_dict_set` takes the strings passed to it (`AV_DICT_DONT_STRDUP_*`).

Releases of reference-counted objects (`X509_free`, `BIO_free`,
`g_object_unref`, `av_buffer_unref`) are deliberately unlisted.

The full list is `src/kagami/engine/external_models.cpp`.
