#include "remote.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QSysInfo>
#include <algorithm>

using namespace std::chrono_literals;
static constexpr int kPort = 47853;

Remote::Remote(QObject *parent) : QObject(parent)
{
    m_poll.callOnTimeout(this, &Remote::refresh);
    connect(&m_udp, &QUdpSocket::readyRead, this, [this] {
        while (m_udp.hasPendingDatagrams()) {
            QByteArray data(qMin<qint64>(m_udp.pendingDatagramSize(), 2048), 0);
            QHostAddress from;
            m_udp.readDatagram(data.data(), data.size(), &from);
            const QJsonObject o = QJsonDocument::fromJson(data).object();
            const int port = o.value(u"port").toInt();
            if (o.value(u"zapframeRecorder").toInt() == 1 && port > 0 && port < 65536)
                emit found(QStringLiteral("http://%1:%2").arg(QHostAddress(from.toIPv4Address()).toString()).arg(port), o.value(u"name").toString().left(60));
        }
    });
}

void Remote::search()
{
    if (m_udp.state() != QAbstractSocket::BoundState && !m_udp.bind(QHostAddress::AnyIPv4, 0))
        return;
    m_udp.writeDatagram("zapframe-recorder?", QHostAddress::Broadcast, kPort);
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        if (i.flags() & QNetworkInterface::IsUp && i.flags() & QNetworkInterface::CanBroadcast)
            for (const QNetworkAddressEntry &e : i.addressEntries())
                if (!e.broadcast().isNull())
                    m_udp.writeDatagram("zapframe-recorder?", e.broadcast(), kPort);
}

QString Remote::normaliseAddress(const QString &typed)
{
    QString t = typed.trimmed();
    if (t.isEmpty())
        return {};
    const bool scheme = t.contains(u"://");
    QUrl url(scheme ? t : u"http://" + t, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != u"http" && url.scheme() != u"https"))
        return {};
    if (url.port() < 0 && url.scheme() == u"http")
        url.setPort(kPort);
    return url.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment | QUrl::RemoveUserInfo).toString();
}

void Remote::use(const QString &address, const QString &token, const QString &other, const QString &id)
{
    ++m_session;
    m_address = address;
    m_token = token;
    m_other = other;
    m_id = id;
    m_state = {};
    m_list.clear();
    m_series.clear();
    m_reached = m_refused = false;
    m_poll.stop();
    if (active()) {
        m_poll.start(m_close ? 5s : 60s);
        refresh();
    }
    emit changed();
}

void Remote::setClose(bool close)
{
    if (m_close == close)
        return;
    m_close = close;
    if (active()) {
        m_poll.start(close ? 5s : 60s);
        if (close)
            refresh();
    }
}

const Recording *Remote::find(const QString &id) const
{
    const auto it = std::find_if(m_list.begin(), m_list.end(), [&](const Recording &r) { return r.id == id; });
    return it == m_list.end() ? nullptr : &*it;
}

QNetworkRequest Remote::request(const QString &base, const QString &path) const
{
    QNetworkRequest q(QUrl(base + path));
    q.setTransferTimeout(15s);
    q.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy); // the token is for this one only
    if (!m_token.isEmpty() && base == m_address)
        q.setRawHeader("Authorization", "Bearer " + m_token.toUtf8());
    return q;
}

QString Remote::problemOf(QNetworkReply *r, const QJsonObject &o)
{
    if (const QString said = o.value(u"error").toString(); !said.isEmpty())
        return said;
    return r->error() == QNetworkReply::NoError ? QString() : QStringLiteral("The recorder can't be reached.");
}

void Remote::take(const QJsonObject &state)
{
    m_state = state;
    const QString id = state.value(u"id").toString(), away = normaliseAddress(this->away());
    const QString other = away.isEmpty() || away == m_address ? m_other : away;
    if (id != m_id || other != m_other) {
        m_id = id;
        m_other = other;
        emit moved();
    }
    m_list.clear();
    m_series.clear();
    for (const QJsonValue &v : state.value(u"recordings").toArray())
        m_list << Recording::fromJson(v.toObject());
    for (const QJsonValue &v : state.value(u"series").toArray())
        m_series << Series::fromJson(v.toObject());
}

void Remote::refresh() { look(false); }

// Leaving home or coming back. The token only goes there once it has said that it is the same recorder.
void Remote::tryOther()
{
    QNetworkRequest q(QUrl(m_other + u"/zapframe"));
    q.setTransferTimeout(8s);
    q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *r = m_net.get(q);
    connect(r, &QNetworkReply::finished, this, [this, r, session = m_session, asked = m_other] {
        r->deleteLater();
        if (session != m_session || asked != m_other || r->error() != QNetworkReply::NoError
            || QJsonDocument::fromJson(r->readAll()).object().value(u"id").toString() != m_id)
            return;
        std::swap(m_address, m_other);
        emit moved();
        look(true);
    });
}

void Remote::look(bool second)
{
    if (!active())
        return;
    QNetworkReply *r = m_net.get(request(m_address, QStringLiteral("/state")));
    connect(r, &QNetworkReply::finished, this, [this, r, second, session = m_session, asked = m_address] {
        r->deleteLater();
        if (session != m_session || asked != m_address)
            return;
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        const bool was = std::exchange(m_reached, r->error() == QNetworkReply::NoError && o.contains(u"recordings"));
        m_refused = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 401;
        if (m_reached && o != m_state) {
            take(o);
            emit changed();
        } else if (was != m_reached) {
            emit changed();
        }
        if (!m_reached && !m_refused && !second && !m_other.isEmpty() && !m_id.isEmpty())
            tryOther();
    });
}

void Remote::post(const QString &path, const QJsonObject &what, Done done)
{
    QNetworkReply *r = m_net.post(request(m_address, path), QJsonDocument(what).toJson(QJsonDocument::Compact));
    connect(r, &QNetworkReply::finished, this, [this, r, done, session = m_session] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        const QString problem = problemOf(r, o);
        if (session == m_session && problem.isEmpty() && o.contains(u"recordings")) {
            m_reached = true;
            take(o);
            emit changed();
        }
        if (done)
            done(problem);
    });
}

void Remote::pair(const QString &address, const QString &code, std::function<void(const QString &, const QString &)> done)
{
    QNetworkReply *r = m_net.post(request(address, QStringLiteral("/pair")), QJsonDocument(QJsonObject{{"code", code.trimmed()}, {"device", QSysInfo::machineHostName().section(u'.', 0, 0)}}).toJson());
    connect(r, &QNetworkReply::finished, this, [r, done] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        const QString token = o.value(u"token").toString();
        const QString problem = problemOf(r, o);
        done(token.isEmpty() && problem.isEmpty() ? QStringLiteral("There is no Zapframe Recorder at that address.") : problem, token);
    });
}
