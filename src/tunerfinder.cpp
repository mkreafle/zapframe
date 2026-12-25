#include "tunerfinder.h"
#include "hdhr.h"

#include <QNetworkDatagram>
#include <QNetworkInterface>

TunerFinder::TunerFinder(QObject *parent) : QObject(parent)
{
    m_again.setInterval(700);
    m_again.callOnTimeout(this, &TunerFinder::ask);
    connect(&m_socket, &QUdpSocket::readyRead, this, [this] {
        while (m_socket.hasPendingDatagrams())
            if (const QString url = Hdhr::discoverReply(m_socket.receiveDatagram().data()); !url.isEmpty())
                emit found(url);
    });
}

void TunerFinder::search()
{
    if (m_socket.state() == QAbstractSocket::UnconnectedState)
        m_socket.bind(QHostAddress::AnyIPv4);
    m_left = 3; // broadcasts get lost, Wi-Fi above all
    ask();
    m_again.start();
}

void TunerFinder::ask()
{
    const QByteArray request = Hdhr::discoverRequest();
    m_socket.writeDatagram(request, QHostAddress::Broadcast, Hdhr::kPort);
    // The general broadcast leaves by one interface only, so address each network as well.
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        if (i.flags().testFlags(QNetworkInterface::IsUp | QNetworkInterface::CanBroadcast))
            for (const QNetworkAddressEntry &a : i.addressEntries())
                if (!a.broadcast().isNull())
                    m_socket.writeDatagram(request, a.broadcast(), Hdhr::kPort);
    if (--m_left <= 0)
        m_again.stop();
}
