#include "reminders.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

namespace Reminders {

QByteArray save(const QList<Reminder> &list)
{
    QJsonArray out;
    for (const Reminder &r : list)
        out << QJsonObject{{"source", r.source}, {"channel", r.channel}, {"start", r.start}, {"stop", r.stop}, {"number", r.number},
                           {"name", r.name}, {"logo", r.logo}, {"title", r.title}, {"subtitle", r.subtitle}, {"desc", r.desc}};
    return QJsonDocument(out).toJson(QJsonDocument::Compact);
}

QList<Reminder> load(const QByteArray &json)
{
    QList<Reminder> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).array()) {
        const QJsonObject o = v.toObject();
        const auto text = [&](const char *key) { return o.value(QLatin1String(key)).toString(); };
        const Reminder r{text("source"), o.value(u"channel").toInt(), o.value(u"start").toInteger(), o.value(u"stop").toInteger(),
                         text("number"), text("name"), text("logo"), text("title"), text("subtitle"), text("desc")};
        if (r.channel && r.start > 0 && r.stop > r.start)
            add(out, r);
    }
    return out;
}

void add(QList<Reminder> &list, const Reminder &r)
{
    list.insert(std::upper_bound(list.begin(), list.end(), r, [](const Reminder &a, const Reminder &b) { return a.start < b.start; }), r);
}

QList<Reminder> takeDue(QList<Reminder> &list, qint64 now)
{
    QList<Reminder> due;
    while (!list.isEmpty() && list.first().start - kLead <= now) {
        const Reminder r = list.takeFirst();
        if (r.stop > now)
            due << r;
    }
    return due;
}

}
