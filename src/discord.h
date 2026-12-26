#pragma once
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <QVariantMap>

// Shows what is on in the Discord app on this device, if the user wants that. Discord listens on a local
// socket; every message is an opcode, a length and JSON.
class Discord : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled MEMBER m_enabled WRITE setEnabled NOTIFY enabledChanged)
    // title, episode, channel, synopsis, start and stop (unix seconds), all optional. An empty map shows nothing.
    Q_PROPERTY(QVariantMap activity MEMBER m_activity WRITE setActivity NOTIFY activityChanged)
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
public:
    explicit Discord(QObject *parent = nullptr);
    ~Discord() override;
    void setEnabled(bool enabled);
    void setActivity(const QVariantMap &activity);
    bool connected() const { return m_ready; }

    static QByteArray frame(quint32 op, const QJsonObject &message);
    static QJsonObject presence(const QVariantMap &activity); // null inside when there is nothing to show
    static QStringList socketPaths(const QString &runtimeDir);

signals:
    void enabledChanged();
    void activityChanged();
    void connectedChanged();

private:
    void connectNext();
    void read();
    void lost();
    void schedule();
    void send();
    void setReady(bool ready);

    QLocalSocket m_socket;
    QStringList m_paths; // still to be tried
    QByteArray m_buffer;
    QTimer m_retry, m_sendTimer, m_giveUp;
    QElapsedTimer m_lastSent;
    QVariantMap m_activity;
    bool m_enabled = false, m_ready = false;
};
