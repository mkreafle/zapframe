#include "hdhr.h"
#include <QDateTime>
#include <QTimeZone>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrlQuery>
#include <QtEndian>
#include <algorithm>
#include <zlib.h>

namespace {
constexpr quint16 kDiscoverRequest = 2, kDiscoverReply = 3;
constexpr quint8 kTagDeviceType = 1, kTagDeviceId = 2, kTagBaseUrl = 0x2a;

quint32 checksum(QByteArrayView data)
{
    return quint32(crc32(0, reinterpret_cast<const Bytef *>(data.data()), uInt(data.size())));
}
}

namespace Hdhr {

QByteArray discoverRequest()
{
    // Any tuner (type 1), any id.
    const QByteArray payload = QByteArray::fromHex("010400000001" "0204ffffffff");
    QByteArray packet(4, 0);
    qToBigEndian(kDiscoverRequest, packet.data());
    qToBigEndian(quint16(payload.size()), packet.data() + 2);
    packet += payload;
    QByteArray crc(4, 0);
    qToLittleEndian(checksum(packet), crc.data());
    return packet + crc;
}

QString discoverReply(const QByteArray &d)
{
    if (d.size() < 8 || qFromBigEndian<quint16>(d.constData()) != kDiscoverReply)
        return {};
    const qsizetype end = 4 + qFromBigEndian<quint16>(d.constData() + 2);
    if (d.size() != end + 4 || qFromLittleEndian<quint32>(d.constData() + end) != checksum(QByteArrayView(d).first(end)))
        return {};
    for (qsizetype i = 4; i + 2 <= end;) {
        const quint8 tag = quint8(d[i++]);
        qsizetype length = quint8(d[i++]);
        if (length & 0x80) { // two-byte length, low seven bits first
            if (i >= end)
                return {};
            length = (length & 0x7f) | (quint8(d[i++]) << 7);
        }
        if (i + length > end)
            return {};
        if (tag == kTagBaseUrl)
            return normaliseAddress(QString::fromLatin1(d.constData() + i, length));
        i += length;
    }
    return {};
}

QString normaliseAddress(const QString &input)
{
    QString s = input.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.contains(u"://"))
        s.prepend(u"http://");
    const QUrl url(s, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || url.scheme() != u"http")
        return {};
    QUrl out;
    out.setScheme(QStringLiteral("http"));
    out.setHost(url.host());
    if (url.port(80) != 80)
        out.setPort(url.port());
    return out.toString();
}

Device parseDevice(const QByteArray &json, const QString &baseUrl)
{
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    if (o.value(u"DeviceID").toString().isEmpty() || !o.contains(u"LineupURL"))
        return {};
    return {o.value(u"DeviceID").toString(), o.value(u"FriendlyName").toString(QStringLiteral("HDHomeRun")),
            o.value(u"DeviceAuth").toString(), baseUrl, o.value(u"TunerCount").toInt()};
}

int channelId(const QString &number)
{
    const QStringList parts = number.split(u'.');
    bool ok = false, okMinor = true;
    const int major = parts[0].toInt(&ok);
    const int minor = parts.size() > 1 ? parts[1].toInt(&okMinor) : 0;
    if (!ok || !okMinor || parts.size() > 2 || major < 0 || major > 99999 || minor < 0 || minor > 9999)
        return 0;
    return major * 10000 + minor;
}

QList<Channel> parseLineup(const QByteArray &json)
{
    QList<Channel> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        Channel c;
        c.number = o.value(u"GuideNumber").toString();
        c.id = channelId(c.number);
        c.url = o.value(u"URL").toString();
        // Copy-protected channels only play in SiliconDust's own apps, if at all.
        if (c.id <= 0 || c.url.isEmpty() || o.value(u"DRM").toInt())
            continue;
        c.num = c.id;
        c.name = o.value(u"GuideName").toString().trimmed();
        c.epgId = c.number;
        if (o.value(u"HD").toInt())
            c.categories << QStringLiteral("hd");
        if (o.value(u"Favorite").toInt())
            c.categories << QStringLiteral("box");
        out << c;
    }
    std::stable_sort(out.begin(), out.end(), [](const Channel &a, const Channel &b) { return a.num < b.num; });
    return out;
}

QUrl guideUrl(const Device &d, bool full)
{
    QUrl url(full ? QStringLiteral("https://api.hdhomerun.com/api/xmltv") : QStringLiteral("https://api.hdhomerun.com/api/guide.php"));
    url.setQuery(u"DeviceAuth=" + QString::fromLatin1(QUrl::toPercentEncoding(d.auth)));
    return url;
}

Listing parseGuide(const QByteArray &data)
{
    Listing out;
    if (data.trimmed().startsWith('[')) {
        for (const QJsonValue &v : QJsonDocument::fromJson(data).array()) {
            const QJsonObject channel = v.toObject();
            const QString number = channel.value(u"GuideNumber").toString();
            if (const QString logo = channel.value(u"ImageURL").toString(); !logo.isEmpty())
                out.logos.insert(number, logo);
            QList<Programme> list;
            for (const QJsonValue &g : channel.value(u"Guide").toArray()) {
                const QJsonObject p = g.toObject();
                Programme one{p.value(u"StartTime").toInteger(), p.value(u"EndTime").toInteger(), p.value(u"Title").toString(),
                                  p.value(u"EpisodeTitle").toString(), p.value(u"Synopsis").toString(),
                                  Epg::episodeLabel(p.value(u"EpisodeNumber").toString())};
                for (const QJsonValue &f : p.value(u"Filter").toArray())
                    one.categories << (f.toString() == u"Movies" ? QStringLiteral("Movie") : f.toString());
                one.image = p.value(u"ImageURL").toString();
                one.poster = p.value(u"PosterURL").toString();
                if (const qint64 first = p.value(u"OriginalAirdate").toInteger(); first > 0)
                    one.date = QDateTime::fromSecsSinceEpoch(first, QTimeZone::UTC).toString(QStringLiteral("yyyyMMdd"));
                one.fresh = p.value(u"First").toInt() == 1;
                list << one;
            }
            if (!list.isEmpty())
                out.guide.insert(number, list);
        }
        return out;
    }
    // XMLTV names channels its own way and gives the number on the side.
    QList<Epg::ChannelInfo> channels;
    const Guide byId = Epg::parse(data, nullptr, &channels);
    for (const Epg::ChannelInfo &c : std::as_const(channels))
        for (const QString &number : c.numbers) {
            if (byId.contains(c.id))
                out.guide.insert(number, byId.value(c.id));
            if (!c.logo.isEmpty())
                out.logos.insert(number, c.logo);
        }
    return out;
}

QString streamProblem(const QByteArray &header, int tuners)
{
    switch (header.trimmed().left(3).toInt()) {
    case 0: return {};
    case 801: return QStringLiteral("The HDHomeRun no longer has this channel. Refresh the channels in Settings.");
    case 804:
    case 805: return tuners > 1 ? QStringLiteral("All %1 HDHomeRun tuners are in use.").arg(tuners)
                                : QStringLiteral("The HDHomeRun tuner is in use.");
    case 802:
    case 811: return QStringLiteral("This channel is copy-protected or not part of your subscription.");
    case 806:
    case 807: return QStringLiteral("The HDHomeRun gets no signal on this channel.");
    }
    return QStringLiteral("The HDHomeRun reported: %1").arg(QString::fromLatin1(header.trimmed()));
}

}
