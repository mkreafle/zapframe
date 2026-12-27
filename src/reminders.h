#pragma once
#include <QByteArray>
#include <QList>
#include <QString>

// Programmes the user wants to be told about when they start.
struct Reminder {
    QString source; // which TV source the channel belongs to
    int channel = 0;
    qint64 start = 0, stop = 0; // unix seconds
    QString number, name, logo; // of the channel, as it may not be loaded when the time comes
    QString title, subtitle, desc;
    bool is(const QString &s, int c, qint64 t) const { return source == s && channel == c && start == t; }
};

namespace Reminders {
constexpr int kLead = 30; // seconds of warning
QByteArray save(const QList<Reminder> &list);
QList<Reminder> load(const QByteArray &json);
void add(QList<Reminder> &list, const Reminder &r); // keeps the list sorted by time
QList<Reminder> takeDue(QList<Reminder> &list, qint64 now); // removes those, and any that are over
}
