#include "headset.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QtConcurrentRun>

namespace {
QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QFile::ReadOnly) ? f.readAll().trimmed() : QByteArray();
}

// Phones have proximity sensors too, where "near" means the opposite of "watching", so this only
// trusts the sensor on ARM SteamOS.
bool onSteamFrame()
{
#ifdef Q_PROCESSOR_ARM_64
    QByteArray os = readFile("/run/host/os-release"); // the real system, seen from a Flatpak
    if (os.isEmpty())
        os = readFile("/etc/os-release");
    return os.split('\n').contains("ID=steamos");
#else
    return false;
#endif
}

QString findSensor()
{
    if (const QString test = qEnvironmentVariable("ZAPFRAME_TEST_SENSOR"); !test.isEmpty())
        return test;
    if (!onSteamFrame())
        return {};
    const QDir devices("/sys/bus/iio/devices");
    for (const QString &name : devices.entryList({"iio:device*"}, QDir::Dirs | QDir::NoDotAndDotDot))
        if (QFile::exists(devices.filePath(name) + "/in_proximity_nearlevel"))
            return devices.filePath(name);
    return {};
}
}

bool Headset::isSteamFrame()
{
    static const bool frame = qEnvironmentVariableIsSet("ZAPFRAME_TEST_SENSOR") || onSteamFrame();
    return frame;
}

Headset::Headset(QObject *parent) : QObject(parent), m_sensor(findSensor())
{
    if (m_sensor.isEmpty())
        return;
    if (readFile(m_sensor + "/in_proximity_raw").isEmpty())
        return;
    qInfo() << "Watching the headset's proximity sensor";
    m_clock.start();
    connect(&m_read, &QFutureWatcher<bool>::finished, this, [this] { apply(m_read.result()); });
    // A reading can take 50 ms, so it happens off the main thread.
    m_timer.callOnTimeout(this, [this] {
        if (m_read.isRunning())
            return;
        m_read.setFuture(QtConcurrent::run([path = m_sensor + "/in_proximity_raw"] {
            bool ok = false;
            const double raw = readFile(path).toDouble(&ok);
            return !ok || raw >= WornFilter::kNear; // unreadable counts as worn: better awake than asleep mid-show
        }));
    });
    m_timer.start(1000);
}

void Headset::apply(bool near)
{
    setWorn(m_filter.update(near, m_clock.elapsed()));
}

void Headset::noteInput()
{
    if (!m_clock.isValid())
        return;
    m_filter.touch(m_clock.elapsed());
    setWorn(true);
}

void Headset::setWorn(bool worn)
{
    if (worn != m_worn) {
        m_worn = worn;
        qInfo() << (worn ? "Headset on: keeping it awake" : "Headset off: it may sleep");
        emit wornChanged();
    }
}
