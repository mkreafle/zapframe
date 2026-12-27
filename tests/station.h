#pragma once
#include "packets.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

// A channel that never ends, with numbered packets, and a picture.
class Station : public QTcpServer
{
public:
    int tuned = 0;
    Station()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QByteArray path = s->readAll().split(' ').value(1);
                if (path == "/poster") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 6\r\nConnection: close\r\n\r\n\xff\xd8pict");
                    return s->disconnectFromHost();
                }
                if (path == "/list.m3u") {
                    const QByteArray body = "#EXTM3U\n#EXTINF:-1 tvg-id=\"five\" tvg-chno=\"5\",Five\n" + url("a").toEncoded() + "\n#EXTINF:-1 tvg-id=\"six\" tvg-chno=\"6\",Six\n" + url("b").toEncoded() + "\n";
                    s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    return s->disconnectFromHost();
                }
                if (path == "/film") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 9000000\r\n\r\n" + packet(0x100, 1) + packet(0x100, 2) + packet(0x100, 3));
                    return;
                }
                ++tuned;
                s->write("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n");
                auto *t = new QTimer(s);
                t->callOnTimeout(s, [this, s] {
                    QByteArray b;
                    for (int i = 0; i < 50; ++i, ++m_n)
                        b += packet(0x100, m_n, m_n % 500 == 0);
                    s->write(b);
                });
                t->start(20);
            });
        });
    }
    QUrl url(const QString &path) const { return QStringLiteral("http://127.0.0.1:%1/%2").arg(serverPort()).arg(path); }

private:
    quint32 m_n = 0;
};
