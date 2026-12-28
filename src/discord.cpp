#include "discord.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QtEndian>

namespace {
constexpr char kApplicationId[] = "1586450872328785993"; // public; names the app in Discord
enum Op : quint32 { Handshake, Frame, Close, Ping, Pong };
// Discord fetches this itself. Never a logo or poster from the guide: their addresses can give the server away.
constexpr char kIcon[] = "https://raw.githubusercontent.com/mkreafle/zapframe/main/art/discord.png";
constexpr quint32 kMaxMessage = 64 * 1024;
constexpr int kSettle = 2000, kInterval = 5000, kRetry = 20000, kAnswer = 5000; // ms

QString fitted(const QString &text, qsizetype most = 128) // Discord wants 2 to 128 characters
{
    const QString s = text.simplified();
    if (s.size() > most) { // cut between words, unless that loses a lot
        const qsizetype space = s.lastIndexOf(u' ', most - 1);
        return s.left(space > most / 2 ? space : most - 1) + u'…';
    }
    return s.size() == 1 ? s + QChar(0x200b) : s; // padded with an invisible one
}
}

Discord::Discord(QObject *parent) : QObject(parent)
{
    for (QTimer *t : {&m_retry, &m_sendTimer, &m_giveUp})
        t->setSingleShot(true);
    m_retry.callOnTimeout(this, [this] {
        m_paths = socketPaths(qEnvironmentVariable("XDG_RUNTIME_DIR"));
        connectNext();
    });
    m_sendTimer.callOnTimeout(this, &Discord::send);
    m_giveUp.callOnTimeout(this, [this] { m_socket.abort(); lost(); });
    connect(&m_socket, &QLocalSocket::connected, this, [this] {
        m_socket.write(frame(Handshake, {{"v", 1}, {"client_id", kApplicationId}}));
    });
    connect(&m_socket, &QLocalSocket::readyRead, this, &Discord::read);
    // Queued, because a failed connection reports it before connectToServer returns.
    connect(&m_socket, &QLocalSocket::errorOccurred, this, &Discord::lost, Qt::QueuedConnection);
}

Discord::~Discord()
{
    m_socket.disconnect(this);
    m_socket.abort(); // Discord clears the activity by itself
}

QStringList Discord::socketPaths(const QString &runtimeDir)
{
    // The app's own place, then where the Flatpaks of Discord and its relatives keep it.
    QStringList paths;
    for (const char *dir : {"", "app/com.discordapp.Discord/", "app/com.discordapp.DiscordCanary/", "app/dev.vencord.Vesktop/",
                            "app/org.equicord.equibop/", ".flatpak/dev.vencord.Vesktop/xdg-run/", ".flatpak/org.equicord.equibop/xdg-run/"})
        paths << runtimeDir + u'/' + QLatin1String(dir) + QStringLiteral("discord-ipc-0");
    return paths;
}

QByteArray Discord::frame(quint32 op, const QJsonObject &message)
{
    const QByteArray json = QJsonDocument(message).toJson(QJsonDocument::Compact);
    QByteArray head(8, Qt::Uninitialized);
    qToLittleEndian(op, head.data());
    qToLittleEndian(quint32(json.size()), head.data() + 4);
    return head + json;
}

QJsonObject Discord::presence(const QVariantMap &activity)
{
    if (activity.isEmpty())
        return {{"activity", QJsonValue::Null}};
    QJsonObject shown{{"type", 3}}; // Watching
    if (const QString s = fitted(activity.value("title").toString()); !s.isEmpty())
        shown["details"] = s;
    // The episode makes room, so that the channel is never cut off.
    const QString channel = fitted(activity.value("channel").toString(), 50);
    const QString episode = fitted(activity.value("episode").toString(), 70);
    if (const QString s = episode.isEmpty() || channel.isEmpty() ? episode + channel : episode + QStringLiteral(" · ") + channel; !s.isEmpty())
        shown["state"] = s;
    if (const QString s = fitted(activity.value("synopsis").toString()); !s.isEmpty())
        shown["assets"] = QJsonObject{{"large_image", kIcon}, {"large_text", s}}; // shown on pointing at the icon
    QJsonObject times;
    for (const auto &[from, to] : {std::pair("start", "start"), std::pair("stop", "end")})
        if (const qint64 t = activity.value(from).toLongLong(); t > 0)
            times[to] = t * 1000;
    if (!times.isEmpty())
        shown["timestamps"] = times;
    return {{"activity", shown}};
}

void Discord::setEnabled(bool enabled)
{
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (enabled) {
        m_retry.start(0);
    } else {
        for (QTimer *t : {&m_retry, &m_sendTimer, &m_giveUp})
            t->stop();
        m_paths.clear();
        m_socket.abort();
        setReady(false);
    }
    emit enabledChanged();
}

void Discord::setActivity(const QVariantMap &activity)
{
    if (m_activity == activity)
        return;
    m_activity = activity;
    schedule();
    emit activityChanged();
}

void Discord::connectNext()
{
    if (!m_enabled)
        return;
    if (m_paths.isEmpty()) {
        m_retry.start(kRetry); // it may be started later
        return;
    }
    m_buffer.clear();
    m_giveUp.start(kAnswer);
    m_socket.connectToServer(m_paths.takeFirst());
}

void Discord::lost()
{
    // An error that was queued before a newer attempt began says nothing about that attempt.
    if (!m_enabled || m_socket.state() != QLocalSocket::UnconnectedState || m_retry.isActive())
        return;
    m_giveUp.stop();
    if (m_ready)
        m_paths.clear(); // it was closed; look again from the start, but not at once
    setReady(false);
    connectNext();
}

void Discord::read()
{
    m_buffer += m_socket.readAll();
    while (m_buffer.size() >= 8) {
        const quint32 op = qFromLittleEndian<quint32>(m_buffer.constData());
        const quint32 size = qFromLittleEndian<quint32>(m_buffer.constData() + 4);
        if (size > kMaxMessage || op == Close) {
            m_socket.abort();
            return lost();
        }
        if (m_buffer.size() < qsizetype(8 + size))
            return;
        const QJsonObject message = QJsonDocument::fromJson(m_buffer.mid(8, size)).object();
        m_buffer.remove(0, 8 + size);
        if (op == Ping) {
            m_socket.write(frame(Pong, message));
        } else if (message["evt"].toString() == u"READY") {
            m_giveUp.stop();
            setReady(true);
            schedule();
        } else if (message["evt"].toString() == u"ERROR") {
            qWarning() << "Discord refused:" << message["data"].toObject()["message"].toString();
        }
    }
}

void Discord::schedule()
{
    // Waits for channel surfing to end, and stays under Discord's limit of 5 updates in 20 seconds.
    if (m_ready)
        m_sendTimer.start(m_lastSent.isValid() ? qMax<qint64>(kSettle, kInterval - m_lastSent.elapsed()) : kSettle);
}

void Discord::send()
{
    if (!m_ready)
        return;
    QJsonObject args = presence(m_activity);
    args["pid"] = QCoreApplication::applicationPid();
    static int nonce = 0;
    m_socket.write(frame(Frame, {{"cmd", "SET_ACTIVITY"}, {"args", args}, {"nonce", QString::number(++nonce)}}));
    m_lastSent.start();
}

void Discord::setReady(bool ready)
{
    if (m_ready != ready) {
        m_ready = ready;
        emit connectedChanged();
    }
}
