#pragma once
#include "tape.h"
#include <QObject>
#include <QThread>
#include <QUrl>

namespace Hls {
struct Segment { qint64 number = 0; QUrl url; double seconds = 0; };
struct List {
    bool valid = false;
    QUrl variant; // a list of lists: the best one
    QList<Segment> segments;
    double target = 6;
    bool ended = false;
    bool plain = true; // false if it needs a real player: encrypted, not a transport stream, or sound of its own
};
List parse(const QByteArray &data, const QUrl &base);
}

// Fetches a live channel into a tape, on a thread of its own. One connection serves everything that is done
// with the channel: watching, going back, and recording.
class Feed : public QObject
{
    Q_OBJECT
public:
    explicit Feed(QObject *parent = nullptr);
    ~Feed() override;
    void start(std::shared_ptr<Tape> tape, const QUrl &url, const QByteArray &userAgent, const QByteArray &referrer);
    void stop();
    static bool handles(const QUrl &url) { return url.scheme() == u"http" || url.scheme() == u"https"; }

signals:
    void lost(int httpStatus); // ended or failed; 0 without an answer
    void unsuitable(); // reachable, but not something for a tape; the player should open the address itself

private:
    class Worker;
    QThread m_thread;
    Worker *m_worker;
    int m_serial = 0;
};
