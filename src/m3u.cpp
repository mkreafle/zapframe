#include "m3u.h"

#include <QCryptographicHash>
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringTokenizer>
#include <QtEndian>
#include <algorithm>

namespace {
// Only addresses that stream. mpv also understands schemes that open local files and devices, and a
// playlist from the internet has no business with those.
bool playable(const QUrl &url)
{
    static const QStringList schemes{"http", "https", "rtsp", "rtsps", "rtmp", "rtmps", "rtp", "udp", "srt", "mms", "mmsh"};
    return url.isValid() && !url.host().isEmpty() && schemes.contains(url.scheme().toLower());
}

// Providers mix films and series into the same list.
bool isRecording(const QUrl &url)
{
    static const QRegularExpression pattern(QStringLiteral("(^|/)(movie|series)/|\\.(mp4|mkv|avi|mov|m4v|wmv)$"),
                                            QRegularExpression::CaseInsensitiveOption);
    return pattern.match(url.path()).hasMatch();
}

// key="value" pairs, also key='value' and key=value. *rest gets what follows the comma after them.
QHash<QString, QString> attributes(QStringView text, QString *rest)
{
    QHash<QString, QString> out;
    qsizetype i = 0;
    const qsizetype n = text.size();
    while (i < n && text[i] != u',') {
        if (text[i].isSpace()) {
            ++i;
            continue;
        }
        const qsizetype start = i;
        while (i < n && text[i] != u'=' && text[i] != u',' && !text[i].isSpace())
            ++i;
        if (i >= n || text[i] != u'=')
            continue; // the duration, or a stray word
        const QString key = text.mid(start, i - start).toString().toLower();
        ++i;
        QStringView value;
        if (i < n && (text[i] == u'"' || text[i] == u'\'')) {
            const qsizetype end = text.indexOf(text[i], i + 1);
            const qsizetype stop = end < 0 ? n : end;
            value = text.mid(i + 1, stop - i - 1);
            i = qMin(n, stop + 1);
        } else {
            const qsizetype from = i;
            while (i < n && text[i] != u',' && !text[i].isSpace())
                ++i;
            value = text.mid(from, i - from);
        }
        out.insert(key, value.trimmed().toString());
    }
    if (rest)
        *rest = i < n ? text.mid(i + 1).trimmed().toString() : QString();
    return out;
}

// Addresses change with every token, so an id comes from what the channel is called. Never 0.
int stableId(const QString &key, QHash<int, bool> &taken)
{
    for (int salt = 0;; ++salt) {
        const QByteArray hash = QCryptographicHash::hash((key + u'\n' + QString::number(salt)).toUtf8(), QCryptographicHash::Md5);
        const int id = int(qFromBigEndian<quint32>(hash.constData()) & 0x7fffffff);
        if (id && !taken.contains(id)) {
            taken.insert(id, true);
            return id;
        }
    }
}

}

namespace M3u {

QList<QUrl> candidates(const QString &input)
{
    const QString s = input.trimmed();
    if (s.isEmpty())
        return {};
    QList<QUrl> out;
    const QStringList tries = s.contains(u"://") ? QStringList{s} : QStringList{u"https://" + s, u"http://" + s};
    for (const QString &t : tries) {
        const QUrl url(t); // tolerant: people paste addresses with spaces in them
        if (url.isValid() && !url.host().isEmpty() && (url.scheme() == u"http" || url.scheme() == u"https"))
            out << url;
    }
    return out;
}

Playlist parse(const QByteArray &data, const QUrl &base)
{
    Playlist out;
    QString text = QString::fromUtf8(data);
    if (text.startsWith(QChar(0xfeff)))
        text.remove(0, 1);
    out.valid = text.trimmed().startsWith(u"#EXTM3U", Qt::CaseInsensitive) || text.contains(u"#EXTINF", Qt::CaseInsensitive);
    if (!out.valid)
        return out;
    if (text.contains(u"#EXT-X-")) { // not a list of channels but one stream
        Channel c;
        c.id = c.num = 1;
        c.number = QStringLiteral("1");
        c.name = QStringLiteral("Live stream");
        c.url = base.toString(QUrl::FullyEncoded);
        out.channels << c;
        return out;
    }

    QHash<QString, QString> info;
    QString title, group, userAgent, referrer;
    QHash<int, bool> taken;
    QSet<QString> groups;
    int position = 0;
    bool allNumbered = true;
    for (QStringView line : QStringTokenizer(text, u'\n')) {
        line = line.trimmed();
        if (line.isEmpty())
            continue;
        const auto tag = [&](QStringView name) { return line.startsWith(name, Qt::CaseInsensitive); };
        if (tag(u"#EXTM3U")) {
            const auto header = attributes(line.mid(7), nullptr);
            for (const char *key : {"x-tvg-url", "url-tvg", "tvg-url"})
                if (out.guideUrl.isEmpty()) // several may be listed; the first will do
                    out.guideUrl = header.value(QString::fromLatin1(key)).section(u',', 0, 0).trimmed();
        } else if (tag(u"#EXTINF:")) {
            info = attributes(line.mid(8), &title);
            group.clear();
            userAgent = info.value(QStringLiteral("user-agent"));
            referrer.clear();
        } else if (tag(u"#EXTGRP:")) {
            group = line.mid(8).trimmed().toString();
        } else if (tag(u"#EXTVLCOPT:http-user-agent=")) {
            userAgent = line.mid(27).toString();
        } else if (tag(u"#EXTVLCOPT:http-referrer=")) {
            referrer = line.mid(25).toString();
        } else if (!line.startsWith(u'#')) {
            // Kodi style: address|User-Agent=...&Referer=...
            const qsizetype bar = line.indexOf(u'|');
            if (bar >= 0)
                for (QStringView part : line.mid(bar + 1).split(u'&')) {
                    const QString value = QUrl::fromPercentEncoding(part.mid(part.indexOf(u'=') + 1).toUtf8());
                    if (part.startsWith(u"user-agent=", Qt::CaseInsensitive))
                        userAgent = value;
                    else if (part.startsWith(u"referer=", Qt::CaseInsensitive) || part.startsWith(u"referrer=", Qt::CaseInsensitive))
                        referrer = value;
                }
            const QUrl url = base.resolved(QUrl((bar < 0 ? line : line.left(bar)).toString()));
            const auto get = [&](const char *a, const char *b = "") {
                const QString v = info.value(QString::fromLatin1(a));
                return v.isEmpty() ? info.value(QString::fromLatin1(b)) : v;
            };
            if (playable(url) && !isRecording(url)) {
                Channel c;
                ++position;
                c.url = url.toString(QUrl::FullyEncoded);
                c.userAgent = userAgent;
                c.referrer = referrer;
                c.logo = get("tvg-logo", "logo");
                c.number = get("tvg-chno", "channel-number");
                c.name = title.isEmpty() ? get("tvg-name") : title;
                if (c.name.isEmpty())
                    c.name = url.host();
                if (!c.number.isEmpty() && c.name.startsWith(c.number + u' ')) // the number is shown anyway
                    c.name = c.name.mid(c.number.size() + 1).trimmed();
                bool ok = false;
                c.number.toDouble(&ok);
                allNumbered = allNumbered && ok;
                c.num = position;
                c.epgId = get("tvg-id", "channel-id");
                c.epgName = get("tvg-name");
                c.id = stableId(c.epgId + u'\n' + c.name, taken);
                const QString named = group.isEmpty() ? get("group-title") : group;
                for (const QString &g : named.split(u';', Qt::SkipEmptyParts)) {
                    const QString name = g.trimmed(), id = u"group:" + name; // cannot clash with Favourites and such
                    if (name.isEmpty() || c.categories.contains(id))
                        continue;
                    c.categories << id;
                    if (!groups.contains(id)) {
                        groups.insert(id);
                        out.categories << Category{id, name};
                    }
                }
                out.channels << c;
            }
            info.clear();
            title.clear();
            group.clear();
            userAgent.clear();
            referrer.clear();
        }
    }
    if (allNumbered) {
        std::stable_sort(out.channels.begin(), out.channels.end(),
                         [](const Channel &a, const Channel &b) { return a.number.toDouble() < b.number.toDouble(); });
    } else {
        for (Channel &c : out.channels) // half a numbering is confusing, so count instead
            c.number = QString::number(c.num);
    }
    if (out.categories.size() == 1)
        out.categories.clear(); // same as All
    return out;
}

}
