#pragma once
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

    // alternate is the same channel in the other container; used when the first keeps failing.
    Q_INVOKABLE void play(const QUrl &url, const QUrl &alternate, const QString &userAgent = {}, const QString &referrer = {});
    Q_INVOKABLE void stop();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void selectTrack(const QString &type, int id); // "audio" or "sub"; id 0 turns it off

signals:
    void stateChanged();
    void awayChanged();
    void tracksChanged();
    void optionsChanged();

private:
    void load();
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
    QVariantList m_audio, m_subs;
    QString m_info;
    int m_pictureMode = 0;
    int m_volume = 100;
    bool m_hardwareDecoding = true;
};
