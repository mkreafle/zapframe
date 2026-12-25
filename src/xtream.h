#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

struct Channel {
    int id = 0;
    int num = 0;
    QString name, logo, epgId;
    QStringList categories;
};

struct Category {
    QString id, name;
};

struct Account {
    QString server, user, password, epgUrl;
    bool isValid() const { return !server.isEmpty() && !user.isEmpty(); }
};

// Pure helpers for the Xtream Codes API; no I/O here so they are easy to test.
namespace Xtream {
QString normaliseServer(const QString &input); // empty if unusable
QUrl apiUrl(const Account &a, const QString &action = {});
QUrl epgUrl(const Account &a);
QUrl streamUrl(const Account &a, int streamId, const QString &format);
QString loginError(const QByteArray &json); // empty when the login is good
QList<Channel> parseChannels(const QByteArray &json);
QList<Category> parseCategories(const QByteArray &json);
}
