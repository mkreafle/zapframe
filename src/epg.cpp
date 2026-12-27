#include "epg.h"

#include <QDateTime>
#include <QTimeZone>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <algorithm>
#include <zlib.h>

namespace Epg {

qint64 parseTime(QStringView text)
{
    text = text.trimmed();
    qsizetype digits = 0;
    while (digits < text.size() && text[digits].isDigit())
        ++digits;
    if (digits < 12)
        return 0;
    const QString stamp = text.left(qMin<qsizetype>(digits, 14)).toString().leftJustified(14, u'0');
    const QDate date(QStringView(stamp).mid(0, 4).toInt(), QStringView(stamp).mid(4, 2).toInt(),
                     QStringView(stamp).mid(6, 2).toInt());
    const QTime time(QStringView(stamp).mid(8, 2).toInt(), QStringView(stamp).mid(10, 2).toInt(),
                     QStringView(stamp).mid(12, 2).toInt());
    if (!date.isValid() || !time.isValid())
        return 0;
    qint64 secs = QDateTime(date, time, QTimeZone::UTC).toSecsSinceEpoch();
    const QStringView zone = text.mid(digits).trimmed();
    if (zone.size() >= 5 && (zone[0] == u'+' || zone[0] == u'-')) {
        const int offset = zone.mid(1, 2).toInt() * 3600 + zone.mid(3, 2).toInt() * 60;
        secs += zone[0] == u'+' ? -offset : offset;
    }
    return secs;
}

QByteArray gunzip(const QByteArray &data)
{
    if (data.size() < 2 || uchar(data[0]) != 0x1f || uchar(data[1]) != 0x8b)
        return data;
    constexpr qsizetype limit = 512 * 1024 * 1024; // guards against decompression bombs
    z_stream z{};
    if (inflateInit2(&z, 15 + 16) != Z_OK)
        return {};
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
    z.avail_in = uInt(data.size());
    QByteArray out, chunk(256 * 1024, Qt::Uninitialized);
    int rc = Z_OK;
    while (rc == Z_OK && out.size() < limit) {
        z.next_out = reinterpret_cast<Bytef *>(chunk.data());
        z.avail_out = uInt(chunk.size());
        rc = inflate(&z, Z_NO_FLUSH);
        out.append(chunk.constData(), chunk.size() - z.avail_out);
    }
    inflateEnd(&z);
    return out;
}

QString nameKey(const QString &name)
{
    QString out;
    for (const QChar c : name)
        if (c.isLetterOrNumber() || c == u'+')
            out += c.toLower();
    return out;
}

QString episodeLabel(const QString &text)
{
    static const QRegularExpression printed(QStringLiteral("^S(\\d{1,4})\\s*E(\\d{1,4})$"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression counted(QStringLiteral("^(\\d*)(?:/\\d*)?\\.(\\d+)(?:/\\d*)?(?:\\.[\\d/]*)?$"));
    if (const auto m = printed.match(text.trimmed()); m.hasMatch())
        return QStringLiteral("S%1 E%2").arg(m.captured(1).toInt()).arg(m.captured(2).toInt());
    if (const auto m = counted.match(QString(text).remove(u' ').trimmed()); m.hasMatch()) {
        const QString episode = QStringLiteral("E%1").arg(m.captured(2).toInt() + 1);
        return m.captured(1).isEmpty() ? episode : QStringLiteral("S%1 %2").arg(m.captured(1).toInt() + 1).arg(episode);
    }
    return {};
}

QString episodeLine(const Programme &p)
{
    return p.episode.isEmpty() || p.subtitle.isEmpty() ? p.episode + p.subtitle : p.episode + QStringLiteral(" · ") + p.subtitle;
}

Listing parseListing(const QByteArray &xml)
{
    Listing out;
    QList<ChannelInfo> channels;
    out.guide = parse(xml, nullptr, &channels);
    for (const ChannelInfo &c : std::as_const(channels)) {
        if (!c.logo.isEmpty())
            out.logos.insert(c.id, c.logo);
        for (const QString &name : c.names)
            if (const QString key = nameKey(name); !key.isEmpty() && !out.names.contains(key))
                out.names.insert(key, c.id);
    }
    return out;
}

Guide parse(const QByteArray &xml, QString *error, QList<ChannelInfo> *channels)
{
    Guide guide;
    QXmlStreamReader r(xml);
    while (!r.atEnd()) {
        if (r.readNext() != QXmlStreamReader::StartElement)
            continue;
        if (channels && r.name() == u"channel") {
            ChannelInfo c;
            c.id = r.attributes().value(u"id").toString();
            while (r.readNextStartElement()) {
                if (r.name() == u"display-name") {
                    c.names << r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (r.name() == u"lcn") {
                    c.numbers << r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else {
                    if (r.name() == u"icon" && c.logo.isEmpty())
                        c.logo = r.attributes().value(u"src").toString();
                    r.skipCurrentElement();
                }
            }
            *channels << c;
            continue;
        }
        if (r.name() != u"programme")
            continue;
        Programme p;
        const QString channel = r.attributes().value(u"channel").toString();
        p.start = parseTime(r.attributes().value(u"start"));
        p.stop = parseTime(r.attributes().value(u"stop"));
        while (r.readNextStartElement()) {
            // Several languages may be present; the first one wins.
            if (r.name() == u"title" && p.title.isEmpty())
                p.title = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            else if (r.name() == u"sub-title" && p.subtitle.isEmpty())
                p.subtitle = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            else if (r.name() == u"episode-num") { // several systems; the first one understood wins
                const bool id = r.attributes().value(u"system") == u"dd_progid";
                const QString text = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                if (id)
                    p.id = text;
                else if (p.episode.isEmpty())
                    p.episode = episodeLabel(text);
            } else if (r.name() == u"category")
                p.categories << r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            else if (r.name() == u"date" && p.date.isEmpty())
                p.date = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            else if (r.name() == u"new" || r.name() == u"premiere") {
                p.fresh = true;
                r.skipCurrentElement();
            } else if (r.name() == u"icon" || r.name() == u"image") {
                const auto a = r.attributes();
                const int w = a.value(u"width").toInt(), h = a.value(u"height").toInt();
                const bool tall = a.value(u"type") == u"poster" || h > w;
                const QString inside = r.name() == u"image" ? r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed() : QString();
                const QString url = inside.isEmpty() ? a.value(u"src").toString() : inside;
                if (QString &to = tall ? p.poster : p.image; to.isEmpty())
                    to = url;
                if (inside.isEmpty() && r.tokenType() != QXmlStreamReader::EndElement)
                    r.skipCurrentElement();
            } else if (r.name() == u"rating" || r.name() == u"credits") {
                while (r.readNextStartElement()) {
                    const QString what = r.name().toString();
                    const QString text = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                    if (what == u"value" && p.rating.isEmpty())
                        p.rating = text;
                    else if (what == u"director" && p.directors.size() < 5)
                        p.directors << text;
                    else if (what == u"actor" && p.actors.size() < 12)
                        p.actors << text;
                }
            }
            else if (r.name() == u"desc" && p.desc.isEmpty())
                p.desc = r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            else
                r.skipCurrentElement();
        }
        if (!r.hasError() && !channel.isEmpty() && p.start > 0)
            guide[channel].append(std::move(p));
    }
    if (r.hasError() && error)
        *error = r.errorString();

    for (auto &list : guide) {
        std::stable_sort(list.begin(), list.end(),
                         [](const Programme &a, const Programme &b) { return a.start < b.start; });
        // A missing or overlapping stop time ends where the next programme begins.
        for (qsizetype i = 0; i < list.size(); ++i) {
            const qint64 next = i + 1 < list.size() ? list[i + 1].start : 0;
            if (list[i].stop <= list[i].start)
                list[i].stop = next > list[i].start ? next : list[i].start + 1800;
            if (next > list[i].start && list[i].stop > next)
                list[i].stop = next;
        }
    }
    return guide;
}

int indexAt(const QList<Programme> &list, qint64 time)
{
    auto it = std::upper_bound(list.begin(), list.end(), time,
                               [](qint64 t, const Programme &p) { return t < p.start; });
    if (it == list.begin())
        return -1;
    --it;
    return time < it->stop ? int(it - list.begin()) : -1;
}

}
