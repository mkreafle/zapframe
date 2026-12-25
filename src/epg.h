#pragma once
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

struct Programme {
    qint64 start = 0; // unix seconds, UTC
    qint64 stop = 0;
    QString title, subtitle, desc;
};

using Guide = QHash<QString, QList<Programme>>; // keyed by XMLTV channel id, sorted by start

namespace Epg {
qint64 parseTime(QStringView text); // XMLTV timestamp -> unix seconds, 0 if invalid
QByteArray gunzip(const QByteArray &data); // returns the input unchanged if it is not gzip
// Parses XMLTV. On malformed input keeps everything read before the error and sets *error.
Guide parse(const QByteArray &xml, QString *error = nullptr);
int indexAt(const QList<Programme> &list, qint64 time); // programme on air at time, or -1
}
