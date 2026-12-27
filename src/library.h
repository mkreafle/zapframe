#pragma once
#include "adbreaks.h"
#include "epg.h"
#include "session.h"
#include <QJsonObject>

// One recording, from being planned to lying in the library.
struct Recording
{
    QString id;
    QString source; // iptv, m3u or hdhr
    int channel = 0;
    QString number, name; // of the channel
    Session::Stream stream;
    Programme programme;
    QString series; // the rule that planned it, if any

    enum State { Planned, Running, Finishing, Waiting, Done, Failed }; // Waiting: for the storage to come back
    State state = Planned;
    QString problem;
    QString path; // in the library, without the extension
    QString kind = QStringLiteral("ts"); // the extension
    QString old; // extension of the file it was converted from, until that is deleted
    bool convert = false; // still to be done
    QString temporary; // while it is running
    QString spare; // file on this device with what the storage couldn't take
    qint64 base = -1; // where that goes in the temporary file; -1 for its end
    qint64 size = 0;
    qint64 began = 0, ended = 0;
    qint64 finished = 0; // when it was put into the library
    AdBreaks::Breaks breaks; // commercials, in seconds
    bool scanned = false; // for these
    int position = 0; // seconds, where somebody stopped watching it

    bool active() const { return state == Running || state == Finishing; }
    QString video() const { return path + u'.' + kind; }
    QJsonObject toJson() const;
    static Recording fromJson(const QJsonObject &o);
};

// Names and descriptions that Jellyfin, Plex and Kodi understand.
namespace Library {
bool isFilm(const Programme &p);
int season(const Programme &p); // the year if the guide has no number
int episode(const Programme &p); // 0 if unknown
QString episodeKey(const Programme &p); // equal for repeats of the same episode or film, empty if that can't be told
QString path(const Programme &p); // Movies/Name (Year)/Name (Year) or Shows/Name/Season 01/Name - S01E02 - Title
QString showFolder(const Programme &p); // Shows/Name, empty for a film
QByteArray nfo(const Recording &r);
QByteArray showNfo(const Programme &p);
}
