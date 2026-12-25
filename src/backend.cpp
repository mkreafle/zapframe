#include "backend.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtConcurrentRun>

using namespace std::chrono_literals;

Backend::Backend(QObject *parent) : QObject(parent)
{
    m_account = {m_settings.value("account/server").toString(), m_settings.value("account/user").toString(),
                 m_settings.value("account/password").toString(), m_settings.value("account/epgUrl").toString()};
    const QList<int> favourites = loadIds("favourites");
    m_favourites = QSet<int>(favourites.begin(), favourites.end());
    m_recent = loadIds("recent");
    m_channels.setFavourites(m_favourites);
    m_channels.setRecent(m_recent);

    m_clock.callOnTimeout(this, [this] { m_channels.refreshNow(); });
    m_clock.start(30s);
    m_guideTimer.callOnTimeout(this, &Backend::loadGuide);
    m_guideTimer.setInterval(3h);
    if (hasAccount())
        QTimer::singleShot(0, this, &Backend::reload);
}

QVariantMap Backend::account() const
{
    return {{"server", m_account.server}, {"user", m_account.user},
            {"password", m_account.password}, {"epgUrl", m_account.epgUrl}};
}

void Backend::set(const char *key, const QVariant &value)
{
    m_settings.setValue(key, value);
    emit preferencesChanged();
}

void Backend::setBusy(bool busy)
{
    if (m_busy != busy) {
        m_busy = busy;
        emit busyChanged();
    }
}

void Backend::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}

void Backend::get(const QUrl &url, Handler ok, std::function<void(const QString &)> fail)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Zapper/" APP_VERSION));
    request.setTransferTimeout(45s);
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, session = m_session, ok, fail] {
        reply->deleteLater();
        if (session != m_session)
            return;
        if (reply->error() == QNetworkReply::NoError)
            return ok(reply->readAll());
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // errorString() can contain the URL, and with it the password, so never show it.
        if (status == 401 || status == 403)
            fail(QStringLiteral("The server rejected that username or password."));
        else if (status)
            fail(QStringLiteral("The server answered with an error (HTTP %1).").arg(status));
        else if (reply->error() == QNetworkReply::SslHandshakeFailedError)
            fail(QStringLiteral("Couldn't make a secure connection. If the server has no HTTPS, start the address with http://"));
        else if (reply->error() == QNetworkReply::HostNotFoundError)
            fail(QStringLiteral("Couldn't find that server. Check the address and your network."));
        else
            fail(QStringLiteral("Couldn't reach the server. Check the address and your network."));
    });
}

void Backend::login(const QString &server, const QString &user, const QString &password, const QString &epgUrl)
{
    Account a{Xtream::normaliseServer(server), user.trimmed(), password, epgUrl.trimmed()};
    if (a.server.isEmpty())
        return setError(QStringLiteral("Enter a server address, such as https://example.com"));
    if (a.user.isEmpty())
        return setError(QStringLiteral("Enter your username."));
    ++m_session;
    setError({});
    setBusy(true);
    get(Xtream::apiUrl(a), [this, a](const QByteArray &data) {
        const QString problem = Xtream::loginError(data);
        if (!problem.isEmpty()) {
            setBusy(false);
            return setError(problem);
        }
        // Channel ids belong to a server, so favourites do not carry over to another one.
        if (a.server != m_settings.value("idsServer").toString()) {
            m_favourites.clear();
            m_recent.clear();
            saveIds("favourites", {});
            saveIds("recent", {});
            m_channels.setFavourites(m_favourites);
            m_channels.setRecent(m_recent);
            m_settings.setValue("idsServer", a.server);
        }
        m_account = a;
        m_settings.setValue("account/server", a.server);
        m_settings.setValue("account/user", a.user);
        m_settings.setValue("account/password", a.password);
        m_settings.setValue("account/epgUrl", a.epgUrl);
        m_settings.sync();
        QFile::setPermissions(m_settings.fileName(), QFile::ReadOwner | QFile::WriteOwner);
        QFile::remove(guideCachePath());
        emit accountChanged();
        emit loggedIn();
        reload();
    }, [this](const QString &why) { setBusy(false); setError(why); });
}

void Backend::logout()
{
    ++m_session;
    m_account = {};
    m_settings.remove("account");
    m_settings.sync();
    QFile::remove(guideCachePath());
    m_guideTimer.stop();
    m_channels.setChannels({});
    m_channels.setGuide({});
    m_categories.clear();
    m_guideStatus.clear();
    ++m_guideRevision;
    setBusy(false);
    setError({});
    emit categoriesChanged();
    emit guideChanged();
    emit accountChanged();
}

void Backend::reload()
{
    if (!hasAccount())
        return;
    ++m_session;
    setError({});
    setBusy(true);
    QFile cache(guideCachePath());
    if (m_guideRevision == 0 && cache.open(QFile::ReadOnly))
        applyGuide(cache.readAll(), true);
    loadChannels();
    loadGuide();
    m_guideTimer.start();
}

void Backend::loadChannels()
{
    get(Xtream::apiUrl(m_account, "get_live_categories"), [this](const QByteArray &data) {
        m_categories.clear();
        for (const Category &c : Xtream::parseCategories(data))
            m_categories << QVariantMap{{"id", c.id}, {"name", c.name}};
        emit categoriesChanged();
    }, [](const QString &) {}); // the channel request reports any problem
    get(Xtream::apiUrl(m_account, "get_live_streams"), [this](const QByteArray &data) {
        const QList<Channel> list = Xtream::parseChannels(data);
        setBusy(false);
        if (list.isEmpty())
            return setError(QStringLiteral("The server didn't return any live channels."));
        m_channels.setChannels(list);
        emit ready();
    }, [this](const QString &why) { setBusy(false); setError(why); });
}

void Backend::loadGuide()
{
    if (m_guideRevision == 0) {
        m_guideStatus = QStringLiteral("Loading guide…");
        emit guideChanged();
    }
    get(Xtream::epgUrl(m_account), [this](const QByteArray &data) { applyGuide(data, false); },
        [this](const QString &) {
            m_guideStatus = m_guideRevision ? QStringLiteral("Couldn't update the guide; showing the last copy")
                                            : QStringLiteral("The guide couldn't be loaded");
            emit guideChanged();
        });
}

void Backend::applyGuide(const QByteArray &data, bool fromCache)
{
    auto *watcher = new QFutureWatcher<Guide>(this);
    connect(watcher, &QFutureWatcher<Guide>::finished, this,
            [this, watcher, data, fromCache, session = m_session] {
        watcher->deleteLater();
        if (session != m_session)
            return;
        const Guide guide = watcher->result();
        if (guide.isEmpty()) {
            if (!fromCache) {
                m_guideStatus = QStringLiteral("The guide has no programmes");
                emit guideChanged();
            }
            return;
        }
        m_channels.setGuide(guide);
        ++m_guideRevision;
        m_guideStatus = QStringLiteral("Guide covers %1 channels").arg(guide.size());
        emit guideChanged();
        if (!fromCache) {
            QSaveFile file(guideCachePath());
            if (file.open(QFile::WriteOnly)) {
                file.write(data);
                file.commit();
            }
        }
    });
    watcher->setFuture(QtConcurrent::run([data] { return Epg::parse(Epg::gunzip(data)); }));
}

QString Backend::guideCachePath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    return dir + "/guide.xml";
}

void Backend::saveIds(const char *key, const QList<int> &ids)
{
    QStringList out;
    for (int id : ids)
        out << QString::number(id);
    m_settings.setValue(key, out.join(u','));
}

QList<int> Backend::loadIds(const char *key) const
{
    // QSettings splits unquoted commas into a list, so accept either form.
    QList<int> out;
    for (const QString &s : m_settings.value(key).toStringList().join(u',').split(u',', Qt::SkipEmptyParts))
        out << s.toInt();
    return out;
}

void Backend::toggleFavourite(int id)
{
    if (!m_favourites.remove(id))
        m_favourites.insert(id);
    saveIds("favourites", m_favourites.values());
    m_channels.setFavourites(m_favourites);
}

void Backend::markWatched(int id)
{
    m_recent.removeAll(id);
    m_recent.prepend(id);
    while (m_recent.size() > 20)
        m_recent.removeLast();
    saveIds("recent", m_recent);
    m_channels.setRecent(m_recent);
}

QVariantMap Backend::channel(int id) const
{
    const Channel *c = m_channels.find(id);
    if (!c)
        return {};
    QVariantMap map{{"id", c->id}, {"num", c->num}, {"name", c->name}, {"logo", c->logo},
                    {"favourite", m_favourites.contains(id)}};
    const QList<Programme> list = m_channels.programmes(id);
    const qint64 t = QDateTime::currentSecsSinceEpoch();
    const auto pack = [](const Programme &p) {
        return QVariantMap{{"title", p.title}, {"subtitle", p.subtitle}, {"desc", p.desc},
                           {"start", p.start}, {"stop", p.stop}};
    };
    if (const int now = Epg::indexAt(list, t); now >= 0)
        map["now"] = pack(list[now]);
    QVariantList upcoming;
    for (const Programme &p : list)
        if (p.start > t && upcoming.size() < 5)
            upcoming << pack(p);
    map["upcoming"] = upcoming;
    return map;
}

QUrl Backend::streamUrl(int id, bool alternate) const
{
    const bool ts = (format() == u"ts") != alternate;
    return Xtream::streamUrl(m_account, id, ts ? QStringLiteral("ts") : QStringLiteral("m3u8"));
}

QVariantList Backend::programmes(int id, double from, double to) const
{
    QVariantList out;
    for (const Programme &p : m_channels.programmes(id)) {
        if (p.start >= to)
            break;
        if (p.stop > from)
            out << QVariantMap{{"title", p.title}, {"subtitle", p.subtitle}, {"desc", p.desc},
                               {"start", p.start}, {"stop", p.stop}};
    }
    return out;
}
