#pragma once
#include "vault.h"
#include <QByteArray>
#include <QString>

#ifdef MENU_TEST
constexpr int lifetime = 6500, selectionLife = 1500;
#else
constexpr int lifetime = 300000, selectionLife = 60000;
#endif

struct State {
    Derived key;
    qint64 expires, selectedUntil;
    char uuid[24];
};
qint64 bootMs();
int serve();
bool child(const char *mode, int input, int output);

class Cache
{
    int dir;
    int command = -1, answer = -1;
    void detach();
    bool send(char op, const QByteArray &payload = {});

  public:
    explicit Cache(const QString &path);
    ~Cache();
    bool load(State &state);
    bool start(State &state);
    void touch(qint64 when);
    void remember(const QByteArray &uuid);
    void lock();
};
