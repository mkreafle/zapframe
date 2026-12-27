#pragma once
#include "library.h"
#include "xtream.h"
#include <QSet>
#include <QHash>
#include <QObject>
#include <QTimer>
#include <atomic>

// Records every episode of a show.
struct Series
{
    QString id, title, source;
    int channel = 0; // 0 for any
    bool onlyNew = false;
    QJsonObject toJson() const;
    static Series fromJson(const QJsonObject &o);
};

// Keeps the plan, records when it is time, and puts the results into the library. It has no part in the
// interface, so that it can also run by itself.
class Recorder : public QObject
{
    Q_OBJECT
public:
    struct Settings {
        QString address, user, password; // of the library: a folder or a network share
        QString spare; // folder on this device for when the library can't be reached
        int before = 60, after = 180; // seconds recorded around the programme
        bool markBreaks = true; // look for commercials afterwards
        int patience = 20000; // ms to wait for the library before going to the spare folder
        bool convert = false; // to mp4, or mkv where that doesn't fit; for what is recorded from then on
    };
    static std::pair<int, int> margins(int choice); // seconds before and after, for the choices 0 to 3
    explicit Recorder(const QString &file, QObject *parent = nullptr); // the plan is kept in this file
    ~Recorder() override;
    void setSettings(const Settings &s);
    // Tells whether somebody is watching a recording. Its file isn't exchanged meanwhile.
    void setWatched(std::function<bool(const QString &id)> f) { m_watched = std::move(f); }
    const Settings &settings() const { return m_settings; }

    const QList<Recording> &recordings() const { return m_list; } // by start
    const QList<Series> &series() const { return m_series; }
    const Recording *find(const QString &id) const;
    const Recording *find(const QString &source, int channel, qint64 start) const; // planned or running

    QString add(Recording r); // its id; the existing one if it is planned already
    void stop(const QString &id); // ends a running one and keeps it, or takes back a planned one
    void remove(const QString &id, bool files); // from the list, and from the library if files is set
    void setPosition(const QString &id, int seconds);
    int running() const { return int(m_jobs.size()); }
    void addSeries(Series s);
    void removeSeries(const QString &id); // and what it has planned
    // Plans what the series rules ask for. Call it when a source's guide has changed.
    void plan(const QString &source, const QList<Channel> &channels, const std::function<QList<Programme>(int)> &guide, const std::function<Session::Stream(int)> &stream);
    void forget(const QString &source); // its channels are gone
    int busyAt(const QString &source, qint64 from, qint64 to) const { return busy(m_list, source, from, to, m_settings.before, m_settings.after); }
    // How many channels of a source are recorded at the same time in that span, at most.
    static int busy(const QList<Recording> &list, const QString &source, qint64 from, qint64 to, int before, int after);

signals:
    void changed();
    void started(const QString &id);
    void finished(const QString &id); // in the library, or failed
    void converted(const QString &id); // or not, then it has a problem

private:
    struct Job;
    struct Scan;
    void scanNext();
    Recording *get(const QString &id);
    void tick();
    void begin(Recording &r);
    void jobDone(const QString &id);
    void save();
    void remember(const QString &key);
    void changedLater();

    QString m_file;
    Settings m_settings;
    QList<Recording> m_list;
    QList<Series> m_series;
    QStringList m_known; // episode keys already recorded
    QHash<QString, std::shared_ptr<Job>> m_jobs;
    QTimer m_tick, m_save;
    std::unique_ptr<Scan> m_scan;
    std::function<bool(const QString &)> m_watched;
    QHash<QString, int> m_misses; // failed conversions
    qint64 m_retryAt = 0, m_scanAt = 0;
};
