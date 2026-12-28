#pragma once
#include "recorder.h"
#include "source.h"
#include <QTcpServer>
#include <QUdpSocket>

// The recorder that runs by itself: Zapframe on other devices finds it, pairs with it, and then plans and plays
// recordings over plain HTTP with a token. It never gives away the logins it was sent.
class Server : public QObject
{
    Q_OBJECT
public:
    static constexpr quint16 kPort = 47853; // TCP for devices, UDP to be found
    Server(const QString &config, const QString &recordings, QObject *parent = nullptr);
    bool listen(quint16 port, const QHostAddress &address = QHostAddress::Any);
    quint16 port() const { return m_tcp.serverPort(); }
    const QString &code() const { return m_code; } // for pairing one device

    struct Request { QByteArray method, path, range, token, body; };
    struct Reply { int status = 200; QJsonObject json; QByteArray body, type; };

private:
    struct Connection;
    void accept();
    void handle(Connection *c);
    Reply answer(const Request &q, const QHostAddress &from);
    Reply pair(const QJsonObject &o);
    Reply setSources(const QJsonObject &o);
    Reply record(const QJsonObject &o);
    void sendFile(Connection *c, const Request &q, const QString &path, const QByteArray &type, const QString &id);
    QJsonObject state() const;
    QString away() const; // its address over Tailscale, for when a device has left home; empty if there is none
    QByteArray page() const;
    bool known(const QByteArray &token) const;
    void newCode();
    void addSource(const QString &kind, const QJsonObject &details);
    void plan(Source *s);
    void apply(); // settings to the recorder
    void save();

    QString m_config, m_folder, m_id, m_name, m_code, m_asking;
    int m_misses = 0;
    qint64 m_lockedUntil = 0;
    QJsonObject m_devices; // hash of the token -> name
    int m_margin = 1;
    bool m_marks = true, m_convert = false;
    QHash<QString, qint64> m_watched; // recording -> when somebody last read it
    std::map<QString, std::unique_ptr<Source>> m_sources;
    Recorder m_recorder;
    QTcpServer m_tcp;
    QUdpSocket m_udp;
    int m_open = 0;
};
