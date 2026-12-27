#pragma once
#include "feed.h"
#include <QTimer>

// A channel being fetched, shared by everything that needs it: the picture and any recordings. It lives as
// long as somebody holds it, and connects again by itself for as long.
class Session : public QObject
{
    Q_OBJECT
public:
    struct Stream { QUrl url, alternate; QByteArray userAgent, referrer; };
    struct Place { // where the tape goes besides memory; without an address nowhere
        QString address, user, password;
        qint64 most = 0;
    };
    // The one for this address if there is one, or a new one.
    static std::shared_ptr<Session> open(const Stream &stream, const Place &place, qint64 memory);
    ~Session() override;

    const std::shared_ptr<Tape> &tape() const { return m_tape; }
    bool unsuitable() const { return m_unsuitable; } // can't be put on a tape
    bool waiting() const { return m_retry.isActive(); }
    int lastStatus() const { return m_status; }
    void restart(bool missed = false); // now; missed: it seemed connected but was of no use
    bool flowing() const; // something arrived in the last seconds, or it has only just begun

signals:
    void lost(); // it will try again
    void restarted(); // what comes now begins at the end of the tape
    void refused(); // see unsuitable

private:
    Session(const Stream &stream, const Place &place, qint64 memory);
    Stream m_stream;
    std::shared_ptr<Tape> m_tape;
    Feed m_feed;
    QTimer m_retry;
    int m_misses = 0, m_status = 0;
    int m_slot = -1;
    bool m_unsuitable = false;
    qint64 m_began = 0;
};
