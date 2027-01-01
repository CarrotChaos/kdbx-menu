#include "vault.h"
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <libgen.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

_Noreturn void fail(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("kdbx-menu: ", stderr);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

_Noreturn void syserr(const char *what)
{
    fail("%s: %s", what, strerror(errno));
}

void *alloc(size_t n)
{
    void *p = calloc(1, n ? n : 1);
    if (!p)
        fail("out of memory");
    return p;
}

void append(Buf *b, const void *p, size_t n)
{
    if (n > LIMIT - b->n)
        fail("database exceeds 256 MiB limit");
    if (b->n + n + 1 > b->cap) {
        size_t cap = (b->n + n + 1) * 3 / 2 + 128;
        Byte *q = alloc(cap);
        if (b->n)
            memcpy(q, b->p, b->n);
        if (b->p) {
            explicit_bzero(b->p, b->n);
            free(b->p);
        }
        b->p = q;
        b->cap = cap;
    }
    if (n)
        memcpy(b->p + b->n, p, n);
    b->n += n;
    b->p[b->n] = 0;
}

void release(Buf *b)
{
    if (b->p) {
        explicit_bzero(b->p, b->n);
        free(b->p);
    }
    *b = (Buf){0};
}

Buf read_fd(int fd, size_t limit)
{
    Buf b = {0};
    Byte chunk[16384];
    for (;;) {
        ssize_t n = read(fd, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            syserr("read");
        if ((size_t)n > limit - b.n)
            fail("input too large");
        append(&b, chunk, n);
        if (!n)
            break;
    }
    explicit_bzero(chunk, sizeof chunk);
    return b;
}

bool write_all(int fd, const void *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        p = (const Byte *)p + w;
        n -= w;
    }
    return true;
}
