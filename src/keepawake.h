#pragma once
#include <QObject>
#include <QTimer>
#include <QDBusUnixFileDescriptor>

typedef struct _XDisplay Display;

// Stops the screen dimming, blanking or sleeping while `active` is true.
//
// Desktops: org.freedesktop.ScreenSaver, or the Inhibit portal where that is missing.
// Everywhere: a logind idle inhibitor.
// SteamOS Game Mode ignores the desktop interfaces. Steam runs its own idle timer, which restarts
// whenever gamescope reports input (the GAMESCOPE_INPUT_COUNTER property). Only key events
// count, not pointer motion, so while active we tap F24, a key nothing uses, through XTEST.
class KeepAwake : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
public:
    explicit KeepAwake(QObject *parent = nullptr);
    ~KeepAwake() override;
    bool active() const { return m_active; }
    void setActive(bool active);
    QString status() const;
    bool gamescope() const { return m_display; }

signals:
    void changed();

private:
    void inhibitDesktop();
    void inhibitPortal();
    void inhibitLogind();
    void release();
    void tap();

    bool m_active = false;
    int m_generation = 0; // discards replies that arrive after release()
    uint m_cookie = 0;
    QString m_portalRequest;
    QDBusUnixFileDescriptor m_logind;
    QTimer m_tapTimer;
    Display *m_display = nullptr; // only set under gamescope
    int m_taps = 0;
};
