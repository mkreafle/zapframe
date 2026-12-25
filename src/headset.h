#pragma once
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QTimer>

// Turns the raw "something is close to the sensor" signal into "being worn", ignoring short gaps.
// Until the sensor has seen someone once, it is not trusted to say that nobody is there: a wrong
// "off" stops the TV, a wrong "on" only costs battery.
class WornFilter
{
public:
    static constexpr qint64 kGraceMs = 10000;
    // Measured on a Steam Frame: 0.7 to 1.4 off the face, 5.6 to 73 on it. The kernel's own
    // in_proximity_nearlevel (220) is on another scale and is never reached.
    static constexpr double kNear = 3;
    bool update(bool near, qint64 nowMs)
    {
        if (near) {
            m_seen = true;
            m_lastNear = nowMs;
        }
        return !m_seen || nowMs - m_lastNear < kGraceMs;
    }
    void touch(qint64 nowMs) { m_lastNear = nowMs; } // someone pressed something
private:
    qint64 m_lastNear = 0;
    bool m_seen = false;
};

// Whether the Steam Frame is on someone's face, from its proximity sensor. Always true on anything
// that is not a Steam Frame, and when the sensor cannot be read.
class Headset : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool worn READ worn NOTIFY wornChanged)
public:
    explicit Headset(QObject *parent = nullptr);
    bool worn() const { return m_worn; }
    static bool isSteamFrame(); // also true when a test sensor stands in for the headset's

public slots:
    void noteInput(); // a button press counts as being there

signals:
    void wornChanged();

private:
    void apply(bool near);
    void setWorn(bool worn);
    QString m_sensor;
    bool m_worn = true;
    WornFilter m_filter;
    QElapsedTimer m_clock;
    QTimer m_timer;
    QFutureWatcher<bool> m_read;
};
