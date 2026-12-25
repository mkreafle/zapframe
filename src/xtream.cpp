#include "xtream.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>
#include <algorithm>

namespace {
// Panels disagree on whether ids are numbers or strings, so accept both.
QString str(const QJsonValue &v) { return v.toVariant().toString(); }
int num(const QJsonValue &v) { return v.toVariant().toInt(); }
QString enc(const QString &s) { return QString::fromLatin1(QUrl::toPercentEncoding(s)); }
QString credentials(const Account &a)
{
    return QStringLiteral("username=%1&password=%2").arg(enc(a.user), enc(a.password));
}
}

namespace Xtream {

QString normaliseServer(const QString &input)
{
    QString s = input.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.contains(u"://"))
        s.prepend(u"https://");
    QUrl url(s, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != u"http" && url.scheme() != u"https"))
        return {};
    // People often paste the whole playlist link; keep only the server part.
    QString path = url.path();
    for (const QString &file : {QStringLiteral("player_api.php"), QStringLiteral("get.php"), QStringLiteral("xmltv.php")})
        if (path.endsWith(file))
            path.chop(file.size());
    while (path.endsWith(u'/'))
        path.chop(1);
    url.setPath(path);
    url.setQuery(QString());
    url.setFragment(QString());
    url.setUserInfo(QString());
    return url.toString(QUrl::FullyEncoded);
}

QUrl apiUrl(const Account &a, const QString &action)
{
    QString s = a.server + u"/player_api.php?" + credentials(a);
    if (!action.isEmpty())
        s += u"&action=" + action;
    return QUrl(s);
}

QUrl epgUrl(const Account &a)
{
    return a.epgUrl.isEmpty() ? QUrl(a.server + u"/xmltv.php?" + credentials(a)) : QUrl(a.epgUrl);
}

QUrl streamUrl(const Account &a, int streamId, const QString &format)
{
    return QUrl(QStringLiteral("%1/live/").arg(a.server) + enc(a.user) + u'/' + enc(a.password) + u'/'
                + QString::number(streamId) + u'.' + format);
}

QString loginError(const QByteArray &json)
{
    const QJsonObject info = QJsonDocument::fromJson(json).object().value(u"user_info").toObject();
    if (info.isEmpty())
        return QStringLiteral("That server didn't answer like an Xtream Codes server. Check the address.");
    if (num(info.value(u"auth")) != 1)
        return QStringLiteral("The server rejected that username or password.");
    const QString status = str(info.value(u"status"));
    if (!status.isEmpty() && status.compare(u"Active", Qt::CaseInsensitive) != 0)
        return QStringLiteral("This account is not active (status: %1).").arg(status);
    return {};
}

QList<Channel> parseChannels(const QByteArray &json)
{
    QList<Channel> out;
    const QJsonArray array = QJsonDocument::fromJson(json).array();
    out.reserve(array.size());
    for (const QJsonValue &v : array) {
        const QJsonObject o = v.toObject();
        Channel c;
        c.id = num(o.value(u"stream_id"));
        if (c.id <= 0)
            continue;
        c.num = num(o.value(u"num"));
        c.number = QString::number(c.num);
        c.name = str(o.value(u"name")).trimmed();
        c.logo = str(o.value(u"stream_icon"));
        c.epgId = str(o.value(u"epg_channel_id"));
        for (const QJsonValue &cat : o.value(u"category_ids").toArray())
            c.categories << str(cat);
        const QString main = str(o.value(u"category_id"));
        if (!main.isEmpty() && !c.categories.contains(main))
            c.categories << main;
        out << c;
    }
    std::stable_sort(out.begin(), out.end(), [](const Channel &a, const Channel &b) { return a.num < b.num; });
    return out;
}

QList<Category> parseCategories(const QByteArray &json)
{
    QList<Category> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        out << Category{str(o.value(u"category_id")), str(o.value(u"category_name"))};
    }
    return out;
}

}
