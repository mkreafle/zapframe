#include "source.h"
#include "m3u.h"
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QtConcurrentRun>

using namespace std::chrono_literals;

Source::Source(const QString &kind, const QJsonObject &d, QObject *parent) : QObject(parent), m_kind(kind), m_details(d)
{
    if (kind == u"iptv")
        m_account = {Xtream::normaliseServer(d.value(u"server").toString()), d.value(u"user").toString(), d.value(u"password").toString(), d.value(u"epgUrl").toString()};
    else if (kind == u"hdhr")
        m_tuner.baseUrl = Hdhr::normaliseAddress(d.value(u"address").toString());
    m_again.setSingleShot(true);
    m_again.callOnTimeout(this, &Source::refresh);
    refresh();
}

void Source::get(const QUrl &url, std::function<void(const QByteArray &)> ok, std::function<void()> fail)
{
    QNetworkRequest q(url);
    q.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Zapframe/" APP_VERSION));
    q.setTransferTimeout(60s);
    QNetworkReply *r = m_net.get(q);
    connect(r, &QNetworkReply::finished, this, [r, ok = std::move(ok), fail = std::move(fail)] {
        r->deleteLater();
        if (r->error() == QNetworkReply::NoError)
            ok(r->readAll());
        else if (fail)
            fail();
    });
}

void Source::failed(const QString &why)
{
    m_problem = why; // what was loaded before stays in use
    m_again.start(5min);
    emit updated();
}

void Source::refresh()
{
    m_again.start(3h);
    if (m_kind == u"hdhr") {
        const auto lost = [this] { failed(QStringLiteral("The HDHomeRun can't be reached.")); };
        get(QUrl(m_tuner.baseUrl + u"/discover.json"), [this, lost](const QByteArray &data) {
            const Hdhr::Device d = Hdhr::parseDevice(data, m_tuner.baseUrl);
            if (!d.isValid())
                return lost();
            m_tuner = d;
            get(QUrl(d.baseUrl + u"/lineup.json"), [this](const QByteArray &data) {
                take(Hdhr::parseLineup(data));
                loadGuide(Hdhr::guideUrl(m_tuner, true), false);
            }, lost);
        }, lost);
    } else if (m_kind == u"m3u") {
        const QUrl url(m_details.value(u"url").toString());
        get(url, [this, url](const QByteArray &data) {
            const M3u::Playlist list = M3u::parse(Epg::gunzip(data), url);
            take(list.channels);
            const QString own = m_details.value(u"epgUrl").toString();
            if (const QList<QUrl> guide = M3u::candidates(own.isEmpty() ? list.guideUrl : own); !guide.isEmpty())
                loadGuide(guide.first());
        }, [this] { failed(QStringLiteral("The playlist can't be loaded.")); });
    } else {
        get(Xtream::apiUrl(m_account, QStringLiteral("get_live_streams")), [this](const QByteArray &data) {
            take(Xtream::parseChannels(data));
            loadGuide(Xtream::epgUrl(m_account));
        }, [this] { failed(QStringLiteral("The IPTV server can't be reached, or rejects the login.")); });
    }
}

void Source::take(const QList<Channel> &channels)
{
    if (channels.isEmpty())
        return failed(QStringLiteral("There are no channels."));
    m_problem.clear();
    m_channels.setChannels(channels);
    emit updated();
}

void Source::loadGuide(const QUrl &url, bool last)
{
    get(url, [this](const QByteArray &data) {
        auto *w = new QFutureWatcher<Listing>(this);
        connect(w, &QFutureWatcher<Listing>::finished, this, [this, w] {
            w->deleteLater();
            const Listing listing = w->result();
            if (listing.guide.isEmpty())
                return failed(QStringLiteral("The guide is empty."));
            m_hasGuide = true;
            m_channels.setGuide(listing);
            emit updated();
        });
        w->setFuture(QtConcurrent::run([data, tuner = m_kind == u"hdhr"] {
            const QByteArray plain = Epg::gunzip(data);
            return tuner ? Hdhr::parseGuide(plain) : Epg::parseListing(plain);
        }));
    }, [this, last] {
        if (last)
            failed(QStringLiteral("The guide can't be loaded."));
        else
            loadGuide(Hdhr::guideUrl(m_tuner, false)); // not every tuner is entitled to the long guide
    });
}

Session::Stream Source::stream(int id) const
{
    const Channel *c = m_channels.find(id);
    if (!c)
        return {};
    const QByteArray agent = c->userAgent.isEmpty() ? "Zapframe/" APP_VERSION : c->userAgent.toUtf8();
    if (!c->url.isEmpty())
        return {QUrl(c->url), {}, agent, c->referrer.toUtf8()};
    return {Xtream::streamUrl(m_account, id, QStringLiteral("ts")), Xtream::streamUrl(m_account, id, QStringLiteral("m3u8")), agent, {}};
}

int Source::match(int id, const QString &number, const QString &name) const
{
    const QString key = Epg::nameKey(name);
    if (const Channel *c = m_channels.find(id); c && (Epg::nameKey(c->name) == key || c->number == number))
        return id;
    for (const Channel &c : m_channels.all())
        if (Epg::nameKey(c.name) == key)
            return c.id;
    return 0;
}
