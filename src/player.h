#pragma once
#include "session.h"
#include <QElapsedTimer>
#include <QQuickFramebufferObject>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <memory>
#include <qqmlregistration.h>

struct mpv_handle;

// Video item backed by libmpv. Live streams drop, so it keeps retrying until told to stop.
class Player : public QQuickFramebufferObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    Q_PROPERTY(int attempt READ attempt NOTIFY stateChanged)
    Q_PROPERTY(bool wanted READ wanted NOTIFY stateChanged) // playing, or trying to
    // Going back in a live channel. Times are in seconds since 1970, as the channel sent it.
    Q_PROPERTY(bool rewindable READ rewindable NOTIFY placeChanged)
    Q_PROPERTY(bool paused MEMBER m_paused WRITE setPaused NOTIFY placeChanged)
    Q_PROPERTY(bool live READ live NOTIFY placeChanged)
    // A recording instead of a channel. Times are then in seconds from its beginning.
    Q_PROPERTY(bool recorded READ recorded NOTIFY placeChanged)
    Q_PROPERTY(bool growing READ growing WRITE setGrowing NOTIFY placeChanged) // still being recorded
    Q_PROPERTY(bool stored READ stored NOTIFY placeChanged) // on the device or share, not only in memory
    Q_PROPERTY(double position READ position NOTIFY placeChanged)
    Q_PROPERTY(double oldest READ oldest NOTIFY placeChanged)
    Q_PROPERTY(double newest READ newest NOTIFY placeChanged)
    Q_PROPERTY(bool away MEMBER m_away WRITE setAway NOTIFY awayChanged) // nobody watching: no stream until they are back
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(QVariantList subtitleTracks READ subtitleTracks NOTIFY tracksChanged)
    Q_PROPERTY(QString streamInfo READ streamInfo NOTIFY tracksChanged)
    Q_PROPERTY(bool hardwareDecoding MEMBER m_hardwareDecoding WRITE setHardwareDecoding NOTIFY optionsChanged)
    Q_PROPERTY(int volume MEMBER m_volume WRITE setVolume NOTIFY optionsChanged) // percent
    Q_PROPERTY(int pictureMode READ pictureMode WRITE setPictureMode NOTIFY optionsChanged)
public:
    enum State { Stopped, Loading, Playing, Buffering, Reconnecting, Failed };
    Q_ENUM(State)

    explicit Player(QQuickItem *parent = nullptr);
    ~Player() override;
    Renderer *createRenderer() const override;

    State state() const { return m_state; }
    int attempt() const { return m_attempt; }
    bool wanted() const { return m_state != Stopped && m_state != Failed; }
    QVariantList audioTracks() const { return m_audio; }
    QVariantList subtitleTracks() const { return m_subs; }
    QString streamInfo() const { return m_info; }
    int pictureMode() const { return m_pictureMode; }
    void setPictureMode(int mode); // 0 fit, 1 zoom, 2 stretch
    void setHardwareDecoding(bool on);
    void setAway(bool away);
    void setVolume(int percent);
    bool rewindable() const { return m_file || (m_tape && !m_direct && m_tape->end() > 0); }
    bool recorded() const { return m_file; }
    bool growing() const { return *m_growing; }
    void setGrowing(bool growing) { *m_growing = growing; emit placeChanged(); }
    bool live() const { return !m_paused && m_goal < 0 && m_atLive; }
    double position() const;
    bool stored() const { return m_tape && m_tape->onStorage(); }
    double oldest() const { return m_tape ? m_tape->beginTime() / 1000.0 : 0; }
    double newest() const { return m_file ? qMax(m_length, m_fileAt) : m_tape ? m_tape->endTime() / 1000.0 : 0; }
    void setPaused(bool paused);
    // Where the tape goes besides memory. An empty address means memory only.
    Q_INVOKABLE void setTapePlace(const QString &address, const QString &user, const QString &password, double most);
    std::shared_ptr<Tape> tape() const { return m_direct ? nullptr : m_tape; }

    // alternate is the same channel in the other container; used when the first keeps failing.
    Q_INVOKABLE void play(const QUrl &url, const QUrl &alternate, const QString &userAgent = {}, const QString &referrer = {});
    // file is as backend.recordingFile gives it
    Q_INVOKABLE void playFile(const QVariantMap &file, double from);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void jump(double seconds); // back if negative
    Q_INVOKABLE void goLive();
    Q_INVOKABLE void selectTrack(const QString &type, int id); // "audio" or "sub"; id 0 turns it off

signals:
    void fileEnded();
    void stateChanged();
    void awayChanged();
    void placeChanged();
    void tracksChanged();
    void optionsChanged();

private:
    void load();
    void openAt(qint64 offset, bool live); // on the tape
    bool command(const QByteArray &address, const QByteArray &options = {});
    void feedLost();
    void join(); // the channel's session
    void leave();
    qint64 place() const; // of the picture, in ms like the tape
    void halt(); // drop the stream but remember the channel
    void streamLost();
    void setState(State state);
    void drainEvents();
    void updateTracks();
    void watchdog();

    std::shared_ptr<mpv_handle> m_mpv;
    QUrl m_url, m_alternate;
    State m_state = Stopped;
    int m_attempt = 0;
    bool m_away = false, m_resume = false;
    qint64 m_entry = -1; // mpv playlist entry we are waiting on
    QTimer m_retryTimer, m_watchdog;
    QElapsedTimer m_lastProgress, m_playingSince;
    double m_position = -1;
    qint64 m_lastTick = 0; // wall clock, to notice that the system slept
    // The session writes the tape and mpv reads it. m_direct: this channel can't be taped, so mpv opens it itself.
    struct Shared { QMutex lock; std::shared_ptr<Tape> tape; QVariantMap file; std::shared_ptr<std::atomic_bool> growing; };
    std::shared_ptr<Shared> m_shared = std::make_shared<Shared>();
    std::shared_ptr<Tape> m_tape;
    std::shared_ptr<Session> m_session;
    QTimer m_jumpTimer;
    QByteArray m_userAgent, m_referrer;
    bool m_direct = true, m_paused = false, m_atLive = true;
    qint64 m_opened = 0, m_base = 0, m_goal = -1; // offset and time where mpv began, and where a jump is going
    double m_played = 0;
    bool m_file = false;
    std::shared_ptr<std::atomic_bool> m_growing = std::make_shared<std::atomic_bool>(false);
    double m_length = 0, m_fileAt = 0;
    Session::Place m_place;
    QVariantList m_audio, m_subs;
    QString m_info;
    int m_pictureMode = 0;
    int m_volume = 100;
    bool m_hardwareDecoding = true;
};
