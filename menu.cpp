#include "cache.h"
#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QInputDialog>
#include <QLineEdit>
#include <QMap>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QTimer>
#include <QtEndian>
#include <openssl/hmac.h>
#include <algorithm>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/mman.h>

using Text = QString;
using Data = QByteArray;
static bool rofi;
static bool waitForMenu(QProcess &job, Cache &cache);

static Data run(const Text &program, const QStringList &args, const Data &input, int timeout,
                int &status, Cache *menuCache = nullptr)
{
    QProcess job;
    status = -1;
    job.start(program, args);
    if (!job.waitForStarted(2500))
        return {};
    if (job.write(input) != input.size())
        return {};
    job.closeWriteChannel();
    if (menuCache ? !waitForMenu(job, *menuCache) : !job.waitForFinished(timeout)) {
        if (menuCache) {
            menuCache->lock();
            status = -2;
        }
        job.kill();
        job.waitForFinished();
        return {};
    }
    if (job.exitStatus() != QProcess::NormalExit)
        return {};
    status = job.exitCode();
    if (status != 0) {
        const auto errors = job.readAllStandardError();
        if (errors.contains("Qt_6.11") || errors.contains("error while loading shared libraries"))
            status = 127;
    }
    auto out = job.readAllStandardOutput();
    if (out.endsWith('\n'))
        out.chop(1);
    return out;
}

// Use only the two supplied helpers. Pin and execute the same file descriptor.
static Data helper(bool otp, const QStringList &args, const Data &input, int &status)
{
    Text name = otp ? "otp" : "passprompt-qt";
#ifdef MENU_TEST
    if (qEnvironmentVariableIsSet("TEST_BIN"))
        return run(qEnvironmentVariable("TEST_BIN") + "/" + name, args, input, 3000, status);
#endif
    auto dir = QCoreApplication::applicationDirPath();
    Text path = dir + "/helpers/" + name;
    if (!QFile::exists(path))
        path = dir + "/" + HELPER_PATH + "/" + name;
    const char *hash = otp ? "82f6ee6abccc7fa9a3b859b30546ab63dee1d4237e9e53bad36fc98056fc8419"
                           : "a2d9492a000b9e2195fa46787ad051a4da0366ab86a6b722727a34ab2625dced";
    int fd =
        open(QFile::encodeName(path).constData(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat st{};
    QFile f;
    if (fd < 0 || fstat(fd, &st) || !S_ISREG(st.st_mode) ||
        (st.st_mode & (S_IWGRP | S_IWOTH | S_ISUID | S_ISGID)) ||
        (st.st_uid != 0 && st.st_uid != geteuid()) || st.st_size != (otp ? 48584 : 27968) ||
        !f.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle) ||
        QCryptographicHash::hash(f.readAll(), QCryptographicHash::Sha256).toHex() != hash)
        fail("missing, unsafe or changed %s helper", qPrintable(name));
    return run(Text("/proc/self/fd/%1").arg(fd), args, input, otp ? 3000 : 300000, status);
}

static constexpr auto retryMessage = "Incorrect password. Try again.";

static Data prompt(bool retry)
{
    int status;
    Data pw = helper(false, {"-m", retry ? retryMessage : "Unlock KDBX database"}, {}, status);
    // The supplied binary is linked to Qt 6.11. Never prompt again on Cancel.
    if (status == 127 || status < 0) {
        pw.fill(0);
        pw = run("/proc/self/exe", {retry ? "--qt-retry" : "--qt-prompt"}, {}, 300000, status);
    }
    if (status < 0 || status == 127)
        fail("cannot launch the Qt password dialog");
    if (status || pw.isEmpty()) {
        pw.fill(0);
        exit(0);
    }
    if (pw.contains('\0') || pw.size() > INPUT_LIMIT)
        fail("invalid password input");
    return pw;
}

static int qtPrompt(int argc, char **argv, bool retry)
{
    QApplication app(argc, argv);
#ifdef MENU_TEST
    if (qEnvironmentVariableIsSet("TEST_QT_DIALOG")) {
        QTimer::singleShot(50, [retry] {
            auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->textEchoMode() != QLineEdit::Password ||
                (retry && dialog->labelText() != retryMessage))
                _exit(4);
            dialog->setTextValue("menu demo");
            dialog->accept();
        });
    }
#endif
    bool ok = false;
    Text text = QInputDialog::getText(nullptr, "Unlock KDBX database",
                                      retry ? retryMessage : "Master password", QLineEdit::Password,
                                      {}, &ok, Qt::WindowFlags(),
                                      Qt::ImhSensitiveData | Qt::ImhNoPredictiveText);
    Data pw = text.toUtf8();
    text.fill(QChar(0));
    bool sent = ok && write_all(1, pw.constData(), pw.size());
    pw.fill(0);
    return sent ? 0 : 1;
}

// Keep the clipboard owner in the foreground of this small, detached process.
// An earlier copy losing ownership exits without clearing the user's next copy.
static int clipOwner()
{
    Buf b = read_fd(0, INPUT_LIMIT);
    bool wayland = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") &&
                   !QStandardPaths::findExecutable("wl-copy").isEmpty();
    QProcess p;
    if (wayland)
        p.start("wl-copy", {"--foreground", "--type", "text/plain;charset=utf-8"});
    else
        p.start("xclip", {"-selection", "clipboard", "-in", "-quiet"});
    bool ok =
        p.waitForStarted(2500) && p.write(reinterpret_cast<const char *>(b.p), b.n) == qint64(b.n);
    release(&b);
    const auto clearAt = bootMs() + 15000;
    p.closeWriteChannel();
    if (!ok)
        return 1;
    if (p.waitForFinished(120)) {
        if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
            return 1;
    }
    if (!write_all(1, "+", 1))
        return 1;
    close(1);
    const int remaining = int(qMax<qint64>(0, clearAt - bootMs()));
    if (p.state() != QProcess::NotRunning && !p.waitForFinished(remaining)) {
        p.terminate();
        if (!p.waitForFinished(500)) {
            p.kill();
            p.waitForFinished();
        }
    }
    return 0;
}

static void copy(const Data &value)
{
    if (value.isEmpty() || value.size() > INPUT_LIMIT)
        fail("field is empty or exceeds 1 MiB");
    int input[2], ack[2];
    if (pipe2(input, O_CLOEXEC) || pipe2(ack, O_CLOEXEC) || !child("--clipboard", input[0], ack[1]))
        syserr("start clipboard owner");
    close(input[0]);
    close(ack[1]);
    bool sent = write_all(input[1], value.constData(), value.size());
    close(input[1]);
    char c = 0;
    pollfd f{ack[0], POLLIN, 0};
    if (!sent || poll(&f, 1, 4000) <= 0 || read(ack[0], &c, 1) != 1 || c != '+')
        fail("copy failed, check xclip (X11) or wl-copy (Wayland)");
    close(ack[0]);
}

struct Token {
    Data seed, raw;
    int period = 30;
    ~Token()
    {
        seed.fill(0);
        raw.fill(0);
    }
    bool parse(Text text);
    Text fallback(qint64 now) const;
};
bool Token::parse(Text text)
{
    raw.clear();
    seed.clear();
    period = 30;
    text = text.trimmed();
    if (text.contains("://")) {
        QUrl url(text, QUrl::StrictMode);
        if (!url.isValid() || url.scheme() != "otpauth" || url.host() != "totp" ||
            !url.userInfo().isEmpty() || url.port() != -1 || url.hasFragment())
            return false;
        QUrlQuery q(url);
        for (const char *key : {"secret", "period", "digits", "algorithm"})
            if (q.allQueryItemValues(key).size() > 1)
                return false;
        if (q.hasQueryItem("digits") && q.queryItemValue("digits") != "6")
            return false;
        if (q.hasQueryItem("algorithm") && q.queryItemValue("algorithm").toUpper() != "SHA1")
            return false;
        if (q.hasQueryItem("period"))
            period = q.queryItemValue("period").toInt();
        if (period < 1 || period > 86400)
            return false;
        text = q.queryItemValue("secret", QUrl::FullyDecoded);
    }
    text.remove(QRegularExpression("[\\s-]"));
    if (!QRegularExpression("^[A-Za-z2-7]{2,1000}={0,6}$").match(text).hasMatch())
        return false;
    text = text.toUpper();
    if (text.endsWith('=') && text.size() % 8)
        return false;
    while (text.endsWith('='))
        text.chop(1);
    seed = text.toLatin1();
    const QByteArray alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    quint32 buffer = 0;
    int bits = 0;
    for (char c : seed) {
        buffer = (buffer << 5) | quint32(alphabet.indexOf(c));
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            raw.append(char(buffer >> bits));
        }
    }
    return bits < 5 && !(buffer & ((1u << bits) - 1)) && !raw.isEmpty();
}

Text Token::fallback(qint64 now) const
{
    if (raw.isEmpty())
        return {};
    quint64 counter = qToBigEndian(quint64(now / period));
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned n;
    if (!HMAC(EVP_sha1(), raw.constData(), raw.size(), reinterpret_cast<unsigned char *>(&counter),
              8, digest, &n) ||
        n != 20)
        return {};
    unsigned value = qFromBigEndian<quint32>(digest + (digest[19] & 15)) & 0x7fffffff;
    explicit_bzero(digest, sizeof digest);
    return Text::number(value % 1000000).rightJustified(6, '0');
}
static Data otpCode(const Data &field)
{
    Token t;
    if (!t.parse(Text::fromUtf8(field)))
        fail("expected a Base32 secret or six-digit SHA-1 otpauth TOTP link");
    int status;
    auto code = helper(true, {"-", Text::number(t.period)}, t.seed + '\n', status);
    if (status == 0 && code.size() == 6 &&
        std::all_of(code.cbegin(), code.cend(), [](char c) { return c >= '0' && c <= '9'; }))
        return code;
    fputs("kdbx-menu: otp unavailable, using built-in SHA-1 TOTP.\n", stderr);
    return t.fallback(QDateTime::currentSecsSinceEpoch()).toLatin1();
}

static Text display(Text value)
{
    static const QRegularExpression controls("[\\p{Cc}\\p{Cf}\\p{Zl}\\p{Zp}]");
    return value.replace(controls, " ").simplified().left(512);
}

static bool is(xmlNode *n, const char *name)
{
    return n && n->type == XML_ELEMENT_NODE && xmlStrEqual(n->name, BAD_CAST name);
}
static Data contents(xmlNode *parent, const char *tag)
{
    for (auto n = parent->children; n; n = n->next)
        if (is(n, tag)) {
            xmlChar *s = xmlNodeGetContent(n);
            Data result(reinterpret_cast<char *>(s));
            xmlFree(s);
            return result;
        }
    return {};
}
struct Entry {
    Data uuid;
    Text label;
    QMap<Text, Data> fields;
};
static void collect(xmlNode *group, const Data &bin, QList<Entry> &entries)
{
    if (!bin.isEmpty() && contents(group, "UUID") == bin)
        return;
    for (auto n = group->children; n; n = n->next) {
        if (is(n, "Group")) {
            collect(n, bin, entries);
            continue;
        }
        if (!is(n, "Entry"))
            continue;
        Entry e;
        e.uuid = contents(n, "UUID");
        if (e.uuid.size() != 24)
            fail("invalid entry UUID");
        for (auto item = n->children; item; item = item->next)
            if (is(item, "String")) {
                Text key = Text::fromUtf8(contents(item, "Key"));
                Data value = contents(item, "Value");
                if (key.isEmpty() || value.isEmpty())
                    continue;
                if (key.compare("otp", Qt::CaseInsensitive) == 0 ||
                    key.compare("totp", Qt::CaseInsensitive) == 0)
                    key = "otp";
                if (e.fields.contains(key))
                    fail("duplicate entry field");
                e.fields.insert(key, value);
            }
        if (e.fields.isEmpty())
            continue;
        e.label = display(Text::fromUtf8(e.fields.take("Title")));
        if (e.label.isEmpty())
            e.label = "(Untitled)";
        auto user = display(Text::fromUtf8(e.fields.value("UserName")));
        if (!user.isEmpty())
            e.label += "/" + user;
        entries.append(std::move(e));
    }
}

// dmenu and rofi report a choice or Escape, but do not send a keystroke
// stream. On X11 the idle counter also covers long searches in one screen.
// Read only elapsed time, and only when approaching the idle deadline.
static qint64 recentInput(qint64 last)
{
    if (qEnvironmentVariableIsEmpty("DISPLAY"))
        return last;
    const bool useXss = !QStandardPaths::findExecutable("xssstate").isEmpty();
    if (!useXss && QStandardPaths::findExecutable("xprintidle").isEmpty())
        return last;
    int status;
    bool valid;
    const auto now = bootMs();
    auto idle = run(useXss ? "xssstate" : "xprintidle", useXss ? QStringList{"-i"} : QStringList{},
                    {}, 750, status)
                    .toLongLong(&valid);
    return status == 0 && valid && idle >= 0 && idle < lifetime ? qMax(last, now - idle) : last;
}

static bool waitForMenu(QProcess &job, Cache &cache)
{
    qint64 last = bootMs();
    cache.touch(last);
    const int interval = qMin(5000, lifetime / 5);
    for (;;) {
        auto left = last + lifetime - bootMs();
        if (left <= 0)
            return false;
        // Take the final idle reading just before expiry so activity in
        // the last polling interval is also counted.
        const auto wait = left > 500 ? qMin<qint64>(left - 500, interval) : left;
        if (job.waitForFinished(int(wait)))
            return bootMs() < last + lifetime;
        if (job.error() != QProcess::Timedout || bootMs() >= last + lifetime)
            return false;
        if (last + lifetime - bootMs() <= 2 * interval) {
            const auto input = recentInput(last);
            if (bootMs() >= last + lifetime)
                return false;
            if (input > last) {
                last = input;
                cache.touch(last);
            }
        }
    }
}

// dmenu can also return arbitrary typed text. Only exit status 1 is Cancel.
constexpr int cancelled = -2;
static int choose(Cache &cache, const QStringList &rows, const Text &title, int lines = 15)
{
    QStringList args;
    if (rofi)
        args << "-dmenu" << "-no-custom" << "-no-sort" << "-lines";
    else
        args << "-l";
    args << Text::number(lines) << "-i" << "-p" << title;
    int status;
    const Data result =
        run(rofi ? "rofi" : "dmenu", args, rows.join('\n').toUtf8() + '\n', 0, status, &cache);
    if (status == -1)
        fail("could not run %s", rofi ? "rofi" : "dmenu");
    if (status == 1)
        return cancelled;
    return status == 0 ? rows.indexOf(Text::fromUtf8(result)) : -1;
}
static Text unique(const Text &label, QSet<Text> &used)
{
    Text row = label;
    for (int i = 2; used.contains(row); i++)
        row = label + "  [" + Text::number(i) + "]";
    used.insert(row);
    return row;
}

static void menu(Database &db, Cache &cache, const Data &last)
{
    QList<Entry> entries;
    collect(db.group, contents(db.meta, "RecycleBinUUID"), entries);
    xmlFreeDoc(db.doc);
    if (entries.isEmpty())
        fail("the database has no entries");
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.label.compare(b.label, Qt::CaseInsensitive) < 0;
    });
    QStringList names;
    QSet<Text> used;
    QSet<Data> ids;
    int index = -1;
    for (const auto &entry : std::as_const(entries)) {
        if (ids.contains(entry.uuid))
            fail("duplicate entry UUID");
        ids.insert(entry.uuid);
        if (last == entry.uuid)
            index = names.size();
        names << unique(entry.label, used);
    }
    for (;;) {
        if (index < 0) {
            index = choose(cache, names, "Entry");
            if (index < 0) {
                if (index == cancelled)
                    cache.remember({});
                return;
            }
            cache.remember(entries.at(index).uuid);
        }
        const auto &entry = entries.at(index);
        QStringList actions, keys;
        used.clear();
        auto field = [&](const Text &key, const Text &label) {
            if (!entry.fields.contains(key))
                return;
            keys << key;
            actions << unique("Copy " + label, used);
        };
        field("UserName", "username");
        field("Password", "password");
        field("otp", "OTP");
        field("URL", "URL");
        field("Notes", "notes");
        for (auto i = entry.fields.cbegin(); i != entry.fields.cend(); ++i) {
            if (keys.contains(i.key()))
                continue;
            const auto name = display(i.key());
            // Titles identify entries. Skip alternate spellings in custom fields too.
            if (name.compare("Title", Qt::CaseInsensitive) != 0)
                field(i.key(), "field  ·  " + name);
        }
        actions << "Lock database";
        int choice = choose(cache, actions, "Action", qMin<int>(15, actions.size()));
        if (choice == cancelled) {
            cache.remember({});
            index = -1;
            continue;
        }
        if (choice < 0)
            return;
        if (choice == keys.size()) {
            cache.lock();
            return;
        }
        cache.touch(bootMs());
        const auto &key = keys.at(choice);
        Data value = entry.fields.value(key);
        if (key == "otp")
            value = otpCode(value);
        copy(value);
        value.fill(0);
        cache.remember(entry.uuid);
        return;
    }
}

int main(int argc, char **argv)
{
    umask(0077);
    rlimit zero{};
    setrlimit(RLIMIT_CORE, &zero);
    prctl(PR_SET_DUMPABLE, 0);
    signal(SIGPIPE, SIG_IGN);
#ifdef MENU_TEST
    if (argc == 2 && !strcmp(argv[1], "--test-totp")) {
        Token t;
        if (!t.parse("GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ") || t.fallback(59) != "287082" ||
            t.fallback(1111111109) != "081804" || t.parse("otpauth://totp/x?secret=MY&secret=ME") ||
            t.parse("otpauth://totp/x?secret=MY&digits=8"))
            return 1;
        return 0;
    }
#endif
    if (argc == 2 && !strcmp(argv[1], "--agent"))
        return serve();
    if (argc == 2 && (!strcmp(argv[1], "--qt-prompt") || !strcmp(argv[1], "--qt-retry")))
        return qtPrompt(argc, argv, !strcmp(argv[1], "--qt-retry"));
    QCoreApplication app(argc, argv);
    if (argc == 2 && !strcmp(argv[1], "--clipboard"))
        return clipOwner();
    Text path;
    bool list = false, lock = false;
    auto args = app.arguments();
    rofi = QStandardPaths::findExecutable("dmenu").isEmpty() &&
           !QStandardPaths::findExecutable("rofi").isEmpty();
    for (int i = 1; i < args.size(); ++i) {
        auto a = args[i];
        if (a == "--rofi")
            rofi = true;
        else if (a == "--dmenu")
            rofi = false;
        else if (a == "--list")
            list = true;
        else if (a == "--lock")
            lock = true;
        else if (a == "--version") {
            printf("KDBX Menu 1.3  %s\n", qPrintable(QCoreApplication::applicationFilePath()));
            return 0;
        } else if (a == "--help") {
            puts("Usage: kdbx-{dmenu,rofi} [--db FILE | FILE] [--list | --lock | "
                 "--version]\nDefaults to "
                 "$KDBX_DB or ~/Passwords.kdbx.");
            return 0;
        } else if (a == "--db" && path.isEmpty() && i + 1 < args.size())
            path = args[++i];
        else if (path.isEmpty() && !a.startsWith('-'))
            path = a;
        else
            fail("invalid option, try --help");
    }
    if (path.isEmpty())
        path = qEnvironmentVariable("KDBX_DB");
    if (path.isEmpty())
        path = QDir::homePath() + "/Passwords.kdbx";
    path = QFileInfo(path).absoluteFilePath();
    Cache cache(path);
    if (lock) {
        cache.lock();
        return 0;
    }
    if (!QFileInfo(path).isFile() || QFileInfo(path).isSymLink() || !QFileInfo(path).isReadable())
        fail("expected a readable regular KDBX file. Use --db FILE");
    Data file = QFile::encodeName(path);
    State s{};
    Session key{};
    Database db{};
    bool cached = cache.load(s);
    if (cached)
        key.derived = s.key;
    if (!cached || !unlock(&db, file.constData(), &key, false)) {
        cache.lock();
        explicit_bzero(&s, sizeof s);
        // Retry only a rejected unlock. File and format errors exit in the reader.
        for (bool retry = false;; retry = true) {
            explicit_bzero(&key, sizeof key);
            db = {};
            Data pw = prompt(retry);
            password(key.composite, pw.constData());
            pw.fill(0);
            if (unlock(&db, file.constData(), &key, true))
                break;
        }
        s.key = key.derived;
        if (!cache.start(s)) {
            fputs("kdbx-menu: secure cache unavailable. This unlock lasts one invocation.\n",
                  stderr);
        }
    }
    Data last;
    if (list)
        cache.remember({});
    if (!list && s.selectedUntil > bootMs())
        last = Data(s.uuid, 24);
    explicit_bzero(&s, sizeof s);
    explicit_bzero(&key, sizeof key);
    menu(db, cache, last);
}
