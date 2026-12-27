#pragma once
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

struct Programme {
    qint64 start = 0; // unix seconds, UTC
    qint64 stop = 0;
    QString title, subtitle, desc;
    QString episode; // "S3 E2", or empty
    // For recordings
    QStringList categories, directors, actors;
    QString image, poster; // wide and tall picture
    QString date; // first shown: 2023 or 20230415
    QString id; // the same for every showing of the same episode or film, if the guide has it
    QString rating;
    bool fresh = false; // marked as new
};

using Guide = QHash<QString, QList<Programme>>; // keyed by XMLTV channel id, sorted by start

struct Listing {
    Guide guide;
    QHash<QString, QString> logos; // same key as the guide
    QHash<QString, QString> names; // Epg::nameKey of a channel's names -> guide key
};

namespace Epg {
struct ChannelInfo {
    QString id, logo;
    QStringList names, numbers;
};
QString nameKey(const QString &name); // "BBC One" and "bbc-one" are the same channel
qint64 parseTime(QStringView text); // XMLTV timestamp -> unix seconds, 0 if invalid
QByteArray gunzip(const QByteArray &data); // returns the input unchanged if it is not gzip
// Parses XMLTV. On malformed input keeps everything read before the error and sets *error.
Guide parse(const QByteArray &xml, QString *error = nullptr, QList<ChannelInfo> *channels = nullptr);
Listing parseListing(const QByteArray &xml);
QString episodeLabel(const QString &text); // from "S03E02" or XMLTV's zero-based "2.1.0/1"
QString episodeLine(const Programme &programme); // number and name, as far as they are known
int indexAt(const QList<Programme> &list, qint64 time); // programme on air at time, or -1
}
