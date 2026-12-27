#pragma once
#include "recorder.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QUdpSocket>
#include <functional>

// A recorder that runs on a server, seen from here.
class Remote : public QObject
{
    Q_OBJECT
public:
    explicit Remote(QObject *parent = nullptr);
    struct Found { QString address, name; };
    void search(); // on this network; found() for each
    static QString normaliseAddress(const QString &typed); // http://host:port, empty if unusable

    // Empty: none. The other address is where it can be reached from elsewhere, or at home if this one is that.
    void use(const QString &address, const QString &token, const QString &other = {}, const QString &id = {});
    bool active() const { return !m_token.isEmpty(); }
    bool reached() const { return m_reached; }
    bool refused() const { return m_refused; } // another device put this one out
    const QString &address() const { return m_address; }
    const QString &other() const { return m_other; }
    const QString &id() const { return m_id; }
    QString away() const { return m_state.value(u"away").toString(); } // over Tailscale
    const QString &token() const { return m_token; }
    QString name() const { return m_state.value(u"name").toString(); }
    QJsonObject sources() const { return m_state.value(u"sources").toObject(); }
    QJsonValue setting(const QString &key) const { return m_state.value(key); }
    QString code() const { return m_state.value(u"code").toString(); } // to pair one more device
    QVariantList devices() const { return m_state.value(u"devices").toArray().toVariantList(); }
    qint64 freeSpace() const { return m_state.value(u"free").toInteger(-1); }
    const QList<Recording> &recordings() const { return m_list; }
    const QList<Series> &series() const { return m_series; }
    const Recording *find(const QString &id) const;

    void refresh();
    void setClose(bool close); // somebody is looking at the list
    // Both call done with a problem in words, or nothing.
    using Done = std::function<void(const QString &problem)>;
    void post(const QString &path, const QJsonObject &what, Done done = {});
    void pair(const QString &address, const QString &code, std::function<void(const QString &problem, const QString &token)> done);

signals:
    void found(const QString &address, const QString &name);
    void changed();
    void moved(); // an address or the id is new

private:
    void tryOther();
    void look(bool second);
    void take(const QJsonObject &state);
    QNetworkRequest request(const QString &base, const QString &path) const;
    static QString problemOf(class QNetworkReply *r, const QJsonObject &o);
    QNetworkAccessManager m_net;
    QUdpSocket m_udp;
    QTimer m_poll;
    QString m_address, m_token, m_other, m_id;
    QJsonObject m_state;
    QList<Recording> m_list;
    QList<Series> m_series;
    bool m_reached = false, m_refused = false, m_close = false;
    int m_session = 0;
};
