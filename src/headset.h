#pragma once
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QObject>
#include <QTimer>

// Turns the raw "something is close to the sensor" signal into "being worn", ignoring short gaps.
class WornFilter
{
public:
    static constexpr qint64 kGraceMs = 10000;
    bool update(bool near, qint64 nowMs)
    {
        if (near)
            m_lastNear = nowMs;
        return nowMs - m_lastNear < kGraceMs;
    }
private:
    qint64 m_lastNear = 0; // the clock starts at zero, so a start off the face gets the grace too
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

signals:
    void wornChanged();

private:
    void apply(bool near);
    QString m_sensor;
    double m_nearLevel = 0;
    bool m_worn = true;
    WornFilter m_filter;
    QElapsedTimer m_clock;
    QTimer m_timer;
    QFutureWatcher<bool> m_read;
};
