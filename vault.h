#ifndef VAULT_H
#define VAULT_H
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <libxml/tree.h>
#include <sys/stat.h>

typedef unsigned char Byte;
typedef struct {
    Byte snapshot[32], transformed[32];
} Derived;
typedef struct {
    Byte composite[32];
    Derived derived;
} Session;
typedef struct {
    Byte *p;
    size_t n, cap;
} Buf;
typedef struct {
    Byte *p;
    size_t n;
} Span;
enum { LIMIT = 256 * 1024 * 1024, INPUT_LIMIT = 1024 * 1024 };
typedef enum { UNSET, ARGON_D, ARGON_ID, AES_KDF } Algorithm;
typedef struct {
    Algorithm type;
    uint32_t memory, lanes, version;
    uint64_t iterations;
} Kdf;
typedef struct {
    Kdf kdf;
    bool gzip, chacha;
    uint32_t version;
    xmlDoc *doc;
    xmlNode *root, *meta, *group;
    struct stat initial;
} Database;

#ifdef __cplusplus
extern "C" {
#define NORETURN [[noreturn]]
#else
#define NORETURN _Noreturn
#endif
NORETURN void fail(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
NORETURN void syserr(const char *what);
void *alloc(size_t n);
void append(Buf *b, const void *p, size_t n);
void release(Buf *b);
Buf read_fd(int fd, size_t limit);
bool write_all(int fd, const void *p, size_t n);
bool unlock(Database *db, const char *path, Session *session, bool opening);
void password(Byte out[32], const char *pw);
#ifdef __cplusplus
}
#endif
#endif
