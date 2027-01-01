#include "cache.h"
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <time.h>
#include <cerrno>

qint64 bootMs()
{
    timespec ts;
    if (clock_gettime(CLOCK_BOOTTIME, &ts))
        syserr("clock");
    return qint64(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

// Exec a clean image so neither the cache nor the clipboard owner keeps
// a copy of the controller's decrypted XML, master password or other fields.
bool child(const char *mode, int input, int output)
{
    pid_t pid = fork();
    if (pid < 0)
        return false;
    if (pid)
        return true;
    if (setsid() < 0 || dup2(input, STDIN_FILENO) < 0 || dup2(output, STDOUT_FILENO) < 0)
        _exit(1);
    int nullfd = open("/dev/null", O_RDWR | O_CLOEXEC);
    if (nullfd < 0 || dup2(nullfd, STDERR_FILENO) < 0)
        _exit(1);
    execl("/proc/self/exe", "kdbx-menu", mode, (char *)nullptr);
    _exit(1);
}

struct Command {
    char op, payload[24];
};
static bool ready(int fd, int ms)
{
    pollfd p{fd, POLLIN, 0};
    return poll(&p, 1, ms) > 0 && (p.revents & POLLIN);
}

int serve()
{
    State s{};
    if (mlock(&s, sizeof s) != 0 || !ready(0, 3000) || read(0, &s, sizeof s) != sizeof s ||
        s.expires > bootMs() + lifetime)
        return 1;
    for (;;) {
        qint64 now = bootMs();
        if (now >= s.expires)
            break;
        if (now >= s.selectedUntil)
            explicit_bzero(s.uuid, sizeof s.uuid);
        if (!ready(0, int(qMin<qint64>(1000, s.expires - now))))
            continue;
        Command c{};
        if (read(0, &c, sizeof c) != sizeof c || bootMs() >= s.expires || c.op == 'q')
            break;
        now = bootMs();
        if (c.op == 't') {
            // A menu may have observed input some time ago. Never count
            // polling itself as activity, or revive an expired session.
            qint64 when;
            memcpy(&when, c.payload, sizeof when);
            if (when >= 0 && when <= now)
                s.expires = qMax(s.expires, when + lifetime);
        } else if (c.op == 's') {
            memcpy(s.uuid, c.payload, sizeof s.uuid);
            s.selectedUntil = s.uuid[0] ? now + selectionLife : 0;
            s.expires = now + lifetime;
        } else if (c.op == '?') {
            s.expires = now + lifetime;
            if (now >= s.selectedUntil)
                explicit_bzero(s.uuid, sizeof s.uuid);
            if (write(1, &s, sizeof s) != sizeof s)
                break;
        }
    }
    explicit_bzero(&s, sizeof s);
    return 0;
}

// Private FIFOs carry only fixed-size records. No cache payload is written
// to a filesystem. An exclusive directory lock serializes menu invocations.
Cache::Cache(const QString &path)
{
    auto base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!base.startsWith('/') || !QFileInfo(base).isWritable())
        base = "/tmp";
    const auto id = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    const auto name =
        QFile::encodeName(base) + "/kdbx-menu-" + QByteArray::number(getuid()) + "-" + id;
    if (mkdir(name.constData(), 0700) && errno != EEXIST)
        syserr("create runtime directory");
    dir = open(name.constData(), O_DIRECTORY | O_NOFOLLOW | O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (dir < 0 || fstat(dir, &st) || st.st_uid != geteuid() || (st.st_mode & 0777) != 0700)
        fail("unsafe runtime directory");
    if (flock(dir, LOCK_EX | LOCK_NB))
        fail("a menu for this database is already open");
    auto channel = [&](const char *key, int flags) {
        int fd = openat(dir, key, flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd >= 0 && (fstat(fd, &st) || !S_ISFIFO(st.st_mode) || st.st_uid != geteuid() ||
                        (st.st_mode & 077) != 0))
            fail("unsafe cache channel");
        return fd;
    };
    answer = channel("out", O_RDONLY);
    command = channel("in", O_WRONLY);
}
void Cache::detach()
{
    if (command >= 0)
        close(command);
    if (answer >= 0)
        close(answer);
    command = answer = -1;
}
Cache::~Cache()
{
    detach();
    close(dir);
}
bool Cache::send(char op, const QByteArray &payload)
{
    Command c{};
    c.op = op;
    if (payload.size() > int(sizeof c.payload))
        return false;
    if (!payload.isEmpty())
        memcpy(c.payload, payload.constData(), payload.size());
    return command >= 0 && write(command, &c, sizeof c) == sizeof c;
}
void Cache::lock()
{
    send('q');
    detach();
    unlinkat(dir, "in", 0);
    unlinkat(dir, "out", 0);
}
bool Cache::load(State &s)
{
    if (answer < 0 || !send('?') || !ready(answer, 1500) || read(answer, &s, sizeof s) != sizeof s)
        return false;
    return bootMs() < s.expires;
}
bool Cache::start(State &s)
{
    lock();
    if (mkfifoat(dir, "in", 0600) || mkfifoat(dir, "out", 0600))
        return false;
    int in = openat(dir, "in", O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    int out = openat(dir, "out", O_RDWR | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW);
    s.expires = bootMs() + lifetime;
    bool ok = in >= 0 && out >= 0 && child("--agent", in, out);
    if (ok) {
        answer = openat(dir, "out", O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
        command = openat(dir, "in", O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    }
    if (in >= 0)
        close(in);
    if (out >= 0)
        close(out);
    State ack{};
    ok = ok && command >= 0 && write(command, &s, sizeof s) == sizeof s && load(ack) &&
         !memcmp(&s.key, &ack.key, sizeof s.key);
    explicit_bzero(&ack, sizeof ack);
    if (!ok)
        lock();
    return ok;
}
void Cache::touch(qint64 when)
{
    send('t', QByteArray::fromRawData(reinterpret_cast<const char *>(&when), sizeof when));
}
void Cache::remember(const QByteArray &uuid)
{
    send('s', uuid);
}
