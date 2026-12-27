#include "library.h"
#include "storage.h"
#include <QDateTime>
#include <QJsonArray>
#include <QRegularExpression>
#include <QXmlStreamWriter>

QJsonObject Recording::toJson() const
{
    const Programme &p = programme;
    QJsonObject o{{"id", id}, {"source", source}, {"channel", channel}, {"number", number}, {"name", name},
        {"url", stream.url.toString()}, {"alternate", stream.alternate.toString()}, {"userAgent", QString::fromUtf8(stream.userAgent)}, {"referrer", QString::fromUtf8(stream.referrer)},
        {"start", p.start}, {"stop", p.stop}, {"title", p.title}, {"subtitle", p.subtitle}, {"desc", p.desc}, {"episode", p.episode},
        {"categories", QJsonArray::fromStringList(p.categories)}, {"directors", QJsonArray::fromStringList(p.directors)}, {"actors", QJsonArray::fromStringList(p.actors)},
        {"image", p.image}, {"poster", p.poster}, {"date", p.date}, {"programme", p.id}, {"rating", p.rating}, {"new", p.fresh},
        {"series", series}, {"state", int(state)}, {"problem", problem}, {"path", path}, {"kind", kind == u"ts" ? QString() : kind}, {"old", old}, {"temporary", temporary}, {"spare", spare}, {"base", base}, {"size", size},
        {"began", began}, {"ended", ended}, {"finished", finished}, {"position", position}};
    QJsonArray marks;
    for (const auto &[from, to] : breaks)
        marks << from << to;
    if (scanned)
        o["breaks"] = marks;
    if (convert)
        o["convert"] = true;
    for (auto it = o.begin(); it != o.end();) // keeps the file small
        it = it->isString() && it->toString().isEmpty() ? o.erase(it) : std::next(it);
    return o;
}

Recording Recording::fromJson(const QJsonObject &o)
{
    const auto s = [&](const char *k) { return o.value(QLatin1String(k)).toString(); };
    const auto l = [&](const char *k) { QStringList out; for (const QJsonValue &v : o.value(QLatin1String(k)).toArray()) out << v.toString(); return out; };
    Recording r;
    r.id = s("id"); r.source = s("source"); r.channel = o.value(u"channel").toInt(); r.number = s("number"); r.name = s("name");
    r.stream = {QUrl(s("url")), QUrl(s("alternate")), s("userAgent").toUtf8(), s("referrer").toUtf8()};
    Programme &p = r.programme;
    p.start = o.value(u"start").toInteger(); p.stop = o.value(u"stop").toInteger();
    p.title = s("title"); p.subtitle = s("subtitle"); p.desc = s("desc"); p.episode = s("episode");
    p.categories = l("categories"); p.directors = l("directors"); p.actors = l("actors");
    p.image = s("image"); p.poster = s("poster"); p.date = s("date"); p.id = s("programme"); p.rating = s("rating"); p.fresh = o.value(u"new").toBool();
    r.series = s("series"); r.state = State(qBound(0, o.value(u"state").toInt(), int(Failed))); r.problem = s("problem");
    r.path = s("path"); r.kind = s("kind"); r.old = s("old"); r.convert = o.value(u"convert").toBool(); r.temporary = s("temporary"); r.spare = s("spare"); r.base = o.value(u"base").toInteger(-1); r.size = o.value(u"size").toInteger();
    r.began = o.value(u"began").toInteger(); r.ended = o.value(u"ended").toInteger(); r.finished = o.value(u"finished").toInteger(); r.position = o.value(u"position").toInt();
    r.scanned = o.contains(u"breaks");
    // They become part of a path.
    if (r.kind != u"mp4" && r.kind != u"mkv")
        r.kind = QStringLiteral("ts");
    if (r.old != u"ts" || r.kind == u"ts")
        r.old.clear();
    const QJsonArray marks = o.value(u"breaks").toArray();
    for (qsizetype i = 0; i + 1 < marks.size(); i += 2)
        r.breaks << qMakePair(marks[i].toDouble(), marks[i + 1].toDouble());
    return r;
}

namespace Library {

static bool hasCategory(const Programme &p, std::initializer_list<const char *> names)
{
    for (const QString &c : p.categories)
        for (const char *n : names)
            if (c.compare(QLatin1String(n), Qt::CaseInsensitive) == 0)
                return true;
    return false;
}

bool isFilm(const Programme &p)
{
    if (!p.episode.isEmpty() || hasCategory(p, {"Series", "Show", "TV Show", "Sitcom", "News", "Sport", "Sports"}))
        return false;
    if (p.id.startsWith(u"MV") || hasCategory(p, {"Movie", "Movies", "Film", "Feature Film"}))
        return true;
    // Some guides don't say it. A film has a director, no episode title, and is long.
    return p.subtitle.isEmpty() && !p.directors.isEmpty() && p.stop - p.start >= 3600 && !p.id.startsWith(u"EP") && !p.id.startsWith(u"SH");
}

static QString number(const Programme &p, QChar what)
{
    const QRegularExpression e(what + QStringLiteral("(\\d+)"));
    return e.match(p.episode).captured(1);
}
static QDate shown(const Programme &p) { return QDateTime::fromSecsSinceEpoch(p.start).date(); }
int episode(const Programme &p) { return number(p, u'E').toInt(); }
int season(const Programme &p)
{
    const QString s = number(p, u'S');
    return !s.isEmpty() ? s.toInt() : episode(p) ? 1 : shown(p).year();
}

QString episodeKey(const Programme &p)
{
    const QString title = Epg::nameKey(p.title);
    if (!p.id.isEmpty() && !p.id.endsWith(u".0000")) // that is only the show in general
        return p.id;
    if (isFilm(p))
        return u"film " + title + u' ' + p.date.left(4);
    if (episode(p))
        return title + QStringLiteral(" %1 %2").arg(season(p)).arg(episode(p));
    return p.subtitle.isEmpty() ? QString() : title + u' ' + Epg::nameKey(p.subtitle);
}

static QString film(const Programme &p)
{
    const QString year = p.date.left(4);
    return Storage::safeName(p.title) + (year.toInt() > 1880 ? u" (" + year + u")" : QString());
}
QString showFolder(const Programme &p) { return isFilm(p) ? QString() : u"Shows/" + Storage::safeName(p.title); }

QString path(const Programme &p)
{
    if (isFilm(p))
        return u"Movies/" + film(p) + u'/' + film(p);
    const auto two = [](int n) { return QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')); };
    const QString title = Storage::safeName(p.title);
    const QString which = episode(p) ? u'S' + two(season(p)) + u'E' + two(episode(p)) : shown(p).toString(Qt::ISODate);
    return showFolder(p) + u"/Season " + two(season(p)) + u'/' + title + u" - " + which
        + (p.subtitle.isEmpty() ? QString() : u" - " + Storage::safeName(p.subtitle));
}

static QString isoDate(const QString &d)
{
    const QDate date = QDate::fromString(d.left(8), QStringLiteral("yyyyMMdd"));
    return date.isValid() ? date.toString(Qt::ISODate) : QString();
}

QByteArray nfo(const Recording &r)
{
    const Programme &p = r.programme;
    const bool isMovie = isFilm(p);
    QByteArray out;
    QXmlStreamWriter x(&out);
    x.setAutoFormatting(true);
    x.writeStartDocument();
    x.writeStartElement(isMovie ? "movie" : "episodedetails");
    const auto put = [&](const char *name, const QString &text) { if (!text.isEmpty()) x.writeTextElement(QLatin1String(name), text); };
    put("title", isMovie || p.subtitle.isEmpty() ? p.title : p.subtitle);
    if (!isMovie) {
        put("showtitle", p.title);
        put("season", QString::number(season(p)));
        if (episode(p))
            put("episode", QString::number(episode(p)));
        const QString first = isoDate(p.date);
        put("aired", first.isEmpty() || !episode(p) ? shown(p).toString(Qt::ISODate) : first);
    } else {
        put("year", p.date.left(4));
        put("premiered", isoDate(p.date));
    }
    put("plot", p.desc);
    put("runtime", QString::number(qRound((p.stop - p.start) / 60.0)));
    put("mpaa", p.rating);
    for (const QString &c : p.categories)
        if (!hasCategory(Programme{.categories = {c}}, {"Movie", "Movies", "Film", "Series"}))
            put("genre", c);
    for (const QString &d : p.directors)
        put("director", d);
    for (const QString &a : p.actors) {
        x.writeStartElement("actor");
        put("name", a);
        x.writeEndElement();
    }
    put("studio", r.name);
    if (!p.id.isEmpty()) {
        x.writeStartElement("uniqueid");
        x.writeAttribute("type", "dd_progid");
        x.writeCharacters(p.id);
        x.writeEndElement();
    }
    put("dateadded", QDateTime::fromSecsSinceEpoch(r.ended ? r.ended : p.stop).toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")));
    x.writeEndElement();
    x.writeEndDocument();
    return out;
}

QByteArray showNfo(const Programme &p)
{
    QByteArray out;
    QXmlStreamWriter x(&out);
    x.setAutoFormatting(true);
    x.writeStartDocument();
    x.writeStartElement("tvshow");
    x.writeTextElement("title", p.title);
    for (const QString &c : p.categories)
        if (c.compare(u"Series", Qt::CaseInsensitive))
            x.writeTextElement("genre", c);
    x.writeEndElement();
    x.writeEndDocument();
    return out;
}
}
