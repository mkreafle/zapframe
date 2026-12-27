#pragma once
#include "channelmodel.h"
#include "hdhr.h"
#include "session.h"
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QTimer>
#include <functional>

// One place that television comes from, with its channels and its guide, kept up to date.
class Source : public QObject
{
    Q_OBJECT
public:
    // kind is iptv, m3u or hdhr. The details are server, user, password and epgUrl, or url and epgUrl, or address.
    Source(const QString &kind, const QJsonObject &details, QObject *parent = nullptr);
    const QString &kind() const { return m_kind; }
    const QJsonObject &details() const { return m_details; }
    const ChannelModel &channels() const { return m_channels; }
    int tuners() const { return m_tuner.tuners; }
    QString problem() const { return m_problem; }
    bool hasGuide() const { return m_hasGuide; }
    Session::Stream stream(int id) const;
    int match(int id, const QString &number, const QString &name) const; // another device's channel; 0 if it isn't here
    void refresh();

signals:
    void updated(); // channels, guide or problem

private:
    void get(const QUrl &url, std::function<void(const QByteArray &)> ok, std::function<void()> fail = {});
    void take(const QList<Channel> &channels);
    void loadGuide(const QUrl &url, bool last = true);
    void failed(const QString &why);

    QString m_kind, m_problem;
    QJsonObject m_details;
    Account m_account;
    Hdhr::Device m_tuner;
    ChannelModel m_channels;
    QNetworkAccessManager m_net;
    QTimer m_again;
    bool m_hasGuide = false;
};
