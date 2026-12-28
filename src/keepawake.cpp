#include "keepawake.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#undef Bool
#undef None

namespace {
constexpr int kF24 = 194 + 8; // evdev KEY_F24 as an X keycode
constexpr auto kTapInterval = std::chrono::seconds(20); // well inside Steam's shortest dim delay

// XTEST is only safe to use under gamescope: a desktop compositor would ask the user for permission.
Display *openGamescopeDisplay()
{
    Display *d = XOpenDisplay(nullptr);
    if (!d)
        return nullptr;
    int event, error, major, minor;
    if (XInternAtom(d, "GAMESCOPE_XWAYLAND_SERVER_ID", True) && XTestQueryExtension(d, &event, &error, &major, &minor))
        return d;
    XCloseDisplay(d);
    return nullptr;
}
}

KeepAwake::KeepAwake(QObject *parent) : QObject(parent), m_display(openGamescopeDisplay())
{
    m_tapTimer.setInterval(kTapInterval);
    connect(&m_tapTimer, &QTimer::timeout, this, &KeepAwake::tap);
}

KeepAwake::~KeepAwake()
{
    release();
    if (m_display)
        XCloseDisplay(m_display);
}

void KeepAwake::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    if (active) {
        inhibitLogind();
        inhibitDesktop();
        if (m_display) {
            tap();
            m_tapTimer.start();
        }
    } else {
        release();
    }
    emit changed();
}

void KeepAwake::tap()
{
    XTestFakeKeyEvent(m_display, kF24, True, CurrentTime);
    XTestFakeKeyEvent(m_display, kF24, False, CurrentTime);
    XSync(m_display, True); // also drops events queued for this connection
    ++m_taps;
    emit changed();
}

void KeepAwake::inhibitDesktop()
{
    auto call = QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
                                               "org.freedesktop.ScreenSaver", "Inhibit");
    call << QStringLiteral("Zapframe") << QStringLiteral("Playing live TV");
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, generation = m_generation] {
        w->deleteLater();
        const QDBusPendingReply<uint> reply = *w;
        if (generation != m_generation) {
            if (!reply.isError()) { // released while the call was in flight
                auto undo = QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
                                                           "org.freedesktop.ScreenSaver", "UnInhibit");
                undo << reply.value();
                QDBusConnection::sessionBus().asyncCall(undo);
            }
            return;
        }
        if (reply.isError())
            return inhibitPortal();
        m_cookie = reply.value();
        emit changed();
    });
}

void KeepAwake::inhibitPortal()
{
    auto call = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                               "org.freedesktop.portal.Inhibit", "Inhibit");
    call << QString() << uint(8) /* idle */ << QVariantMap{{"reason", QStringLiteral("Playing live TV")}};
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, generation = m_generation] {
        w->deleteLater();
        const QDBusPendingReply<QDBusObjectPath> reply = *w;
        if (reply.isError())
            return;
        if (generation != m_generation) {
            QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(
                "org.freedesktop.portal.Desktop", reply.value().path(), "org.freedesktop.portal.Request", "Close"));
            return;
        }
        m_portalRequest = reply.value().path();
        emit changed();
    });
}

void KeepAwake::inhibitLogind()
{
    auto call = QDBusMessage::createMethodCall("org.freedesktop.login1", "/org/freedesktop/login1",
                                               "org.freedesktop.login1.Manager", "Inhibit");
    call << QStringLiteral("idle") << QStringLiteral("Zapframe") << QStringLiteral("Playing live TV") << QStringLiteral("block");
    auto *w = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call), this);
    connect(w, &QDBusPendingCallWatcher::finished, this, [this, w, generation = m_generation] {
        w->deleteLater();
        const QDBusPendingReply<QDBusUnixFileDescriptor> reply = *w;
        if (reply.isError() || generation != m_generation)
            return; // dropping the descriptor releases the lock
        m_logind = reply.value();
        emit changed();
    });
}

void KeepAwake::release()
{
    ++m_generation;
    m_tapTimer.stop();
    m_logind = {};
    if (m_cookie) {
        auto call = QDBusMessage::createMethodCall("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
                                                   "org.freedesktop.ScreenSaver", "UnInhibit");
        call << m_cookie;
        QDBusConnection::sessionBus().call(call, QDBus::NoBlock);
        m_cookie = 0;
    }
    if (!m_portalRequest.isEmpty()) {
        QDBusConnection::sessionBus().call(QDBusMessage::createMethodCall(
            "org.freedesktop.portal.Desktop", m_portalRequest, "org.freedesktop.portal.Request", "Close"), QDBus::NoBlock);
        m_portalRequest.clear();
    }
}

QString KeepAwake::status() const
{
    if (!m_active)
        return QStringLiteral("Idle: the screen may dim until a channel plays");
    QStringList via;
    if (m_display)
        via << QStringLiteral("Game Mode (%1 signals sent)").arg(m_taps);
    if (m_cookie)
        via << QStringLiteral("desktop");
    if (!m_portalRequest.isEmpty())
        via << QStringLiteral("desktop portal");
    if (m_logind.isValid())
        via << QStringLiteral("system");
    return via.isEmpty() ? QStringLiteral("Nothing on this system accepted the request")
                         : QStringLiteral("Holding the screen on through: ") + via.join(QStringLiteral(", "));
}
