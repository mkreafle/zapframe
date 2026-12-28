#include "backend.h"
#include "storage.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <algorithm>

using namespace std::chrono_literals;

Backend::Backend(QObject *parent)
    : QObject(parent), m_recorder(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/recordings.json")
{
    placeRecordings();
    connect(&m_recorder, &Recorder::changed, this, &Backend::recordingsChanged);
    connect(&m_remote, &Remote::changed, this, &Backend::recordingsChanged);
    connect(&m_remote, &Remote::changed, this, &Backend::takeRecorderSettings);
    connect(&m_remote, &Remote::found, this, [this](const QString &address) {
        if (std::exchange(m_recorderFound, address) != address)
            emit recorderFoundChanged();
    });
    connect(&m_remote, &Remote::moved, this, [this] {
        m_settings.setValue("recorder/address", m_remote.address());
        m_settings.setValue("recorder/other", m_remote.other());
        m_settings.setValue("recorder/id", m_remote.id());
    });
    m_remote.use(m_settings.value("recorder/address").toString(), m_settings.value("recorder/token").toString(), m_settings.value("recorder/other").toString(), m_settings.value("recorder/id").toString());
    connect(&m_recorder, &Recorder::finished, this, [this](const QString &id) {
        if (const Recording *r = m_recorder.find(id); r && r->state == Recording::Failed)
            emit recordingFailed(describe(*r));
    });
    m_account = {m_settings.value("account/server").toString(), m_settings.value("account/user").toString(),
                 m_settings.value("account/password").toString(), m_settings.value("account/epgUrl").toString()};
    m_tuner.baseUrl = m_settings.value("tuner/address").toString();
    m_tuner.id = m_settings.value("tuner/id").toString();
    m_tuner.name = m_settings.value("tuner/name").toString();
    m_tuner.tuners = m_settings.value("tuner/count").toInt();
    m_playlistUrl = m_settings.value("playlist/url").toString();
    m_playlistEpg = m_settings.value("playlist/epgUrl").toString();
    const QString last = m_settings.value("source").toString();
    enterSource(has(last) ? last : hasSource() ? sources().first().toMap().value("id").toString() : QStringLiteral("iptv"));

    m_clock.callOnTimeout(this, [this] { m_channels.refreshNow(); });
    m_clock.start(30s);
    m_reminders = Reminders::load(m_settings.value("reminders").toByteArray());
    m_reminderTimer.callOnTimeout(this, &Backend::checkReminders);
    m_reminderTimer.start(5s);
    m_guideTimer.callOnTimeout(this, &Backend::loadGuide);
    m_guideTimer.setInterval(3h);
    if (hasSource())
        QTimer::singleShot(0, this, &Backend::reload);
    connect(&m_finder, &TunerFinder::found, this, [this](const QString &url) {
        if (url != m_tuner.baseUrl || m_tuner.auth.isEmpty())
            probeTuner(url, false);
    });
    QTimer::singleShot(0, &m_finder, &TunerFinder::search);
}

QByteArray Backend::key(const char *name) const
{
    return (onTuner() ? "tuner/" : m_source == u"m3u" ? "playlist/" : "") + QByteArray(name);
}

bool Backend::has(const QString &source) const
{
    return source == u"hdhr" ? hasTuner() : source == u"m3u" ? hasPlaylist() : source == u"iptv" && hasAccount();
}

QVariantList Backend::sources() const
{
    QVariantList out;
    for (const auto &[id, name] : {std::pair{"iptv", "IPTV"}, {"m3u", "Playlist"}, {"hdhr", "HDHomeRun"}})
        if (has(QString::fromLatin1(id)))
            out << QVariantMap{{"id", id}, {"name", name}};
    return out;
}

QString Backend::rewindFolder() { return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/rewind"; }

QVariantMap Backend::share(const QString &which) const
{
    return {{"address", m_settings.value(which + "/share").toString()}, {"user", m_settings.value(which + "/user").toString()},
            {"password", m_settings.value(which + "/password").toString()}};
}

void Backend::clearShareProblem()
{
    m_shareProblem.clear();
    emit shareChanged();
}

void Backend::saveShare(const QString &which, const QString &typed, const QString &user, const QString &password)
{
    if (m_shareBusy)
        return;
    const QString address = Storage::networkAddress(typed);
    if (address.isEmpty()) {
        m_shareProblem = QStringLiteral("Enter the share's address, such as smb://server/share");
        emit shareChanged();
        return;
    }
    m_shareBusy = true;
    m_shareProblem.clear();
    emit shareChanged();
    QtConcurrent::run([address, user, password] {
        QString problem;
        const auto s = Storage::open(address, user.trimmed(), password, &problem);
        if (s) {
            const QString probe = QStringLiteral(".zapframe-test-%1").arg(QDateTime::currentMSecsSinceEpoch());
            if (!s->writeAll(probe, "test"))
                problem = QStringLiteral("Zapframe isn't allowed to write there, or it is full.");
            s->remove(probe);
        }
        return problem;
    }).then(this, [=, this](const QString &problem) {
        m_shareBusy = false;
        m_shareProblem = problem;
        if (problem.isEmpty()) {
            m_settings.setValue(which + "/share", address);
            m_settings.setValue(which + "/user", user.trimmed());
            m_settings.setValue(which + "/password", password);
            saveSettings();
            placeRecordings();
            emit preferencesChanged();
        }
        emit shareChanged();
        if (problem.isEmpty())
            emit shareSaved();
    });
}

void Backend::leaveSource()
{
    ++m_session;
    clearChannels();
    if (hasSource())
        setSource(sources().first().toMap().value("id").toString());
}

void Backend::saveSettings()
{
    m_settings.sync();
    QFile::setPermissions(m_settings.fileName(), QFile::ReadOwner | QFile::WriteOwner); // it holds logins
}

void Backend::enterSource(const QString &source)
{
    m_source = source;
    const QList<int> favourites = loadIds("favourites");
    m_favourites = QSet<int>(favourites.begin(), favourites.end());
    m_recent = loadIds("recent");
    const QList<int> hidden = loadIds("hidden");
    m_hidden = QSet<int>(hidden.begin(), hidden.end());
    m_channels.setFavourites(m_favourites);
    m_channels.setRecent(m_recent);
    m_channels.setHidden(m_hidden);
    emit hiddenChanged();
}

void Backend::clearChannels()
{
    m_guideTimer.stop();
    m_channels.setChannels({});
    m_channels.setGuide({});
    m_categories.clear();
    m_guideStatus.clear();
    m_haveGuide = false;
    ++m_guideRevision;
    setBusy(false);
    setError({});
    clearProblem();
    emit categoriesChanged();
    emit guideChanged();
}

void Backend::setSource(const QString &source)
{
    if (source == m_source || !has(source))
        return;
    ++m_session;
    clearChannels();
    enterSource(source);
    m_settings.setValue("source", source);
    emit sourceChanged();
    reload();
}

QString Backend::tunerInfo() const
{
    if (!hasTuner())
        return {};
    return QStringLiteral("%1 at %2").arg(m_tuner.name, QUrl(m_tuner.baseUrl).host())
        + (m_tuner.tuners ? QStringLiteral(", %1 tuner%2").arg(m_tuner.tuners).arg(m_tuner.tuners == 1 ? "" : "s") : QString());
}

void Backend::saveTuner(const Hdhr::Device &tuner)
{
    m_tuner = tuner;
    m_settings.setValue("tuner/address", tuner.baseUrl);
    m_settings.setValue("tuner/id", tuner.id);
    m_settings.setValue("tuner/name", tuner.name);
    m_settings.setValue("tuner/count", tuner.tuners);
    emit accountChanged();
}

void Backend::addTuner(const QString &address)
{
    const QString url = Hdhr::normaliseAddress(address);
    if (url.isEmpty())
        return setError(QStringLiteral("Enter the HDHomeRun's address, such as 192.168.1.20"));
    setError({});
    probeTuner(url, true);
}

void Backend::probeTuner(const QString &baseUrl, bool use)
{
    get(QUrl(baseUrl + u"/discover.json"), [this, baseUrl, use](const QByteArray &data) {
        const Hdhr::Device tuner = Hdhr::parseDevice(data, baseUrl);
        if (!tuner.isValid()) {
            if (use)
                setError(QStringLiteral("There is no HDHomeRun at that address."));
            return;
        }
        // With several on the network, stay with the one already in use.
        if (!use && !m_tunerLost && !m_tuner.id.isEmpty() && tuner.id != m_tuner.id)
            return;
        const bool moved = tuner.baseUrl != m_tuner.baseUrl;
        saveTuner(tuner);
        if (use && !onTuner())
            setSource(QStringLiteral("hdhr"));
        else if (onTuner() && (use || moved))
            reload();
    }, [this, use](const QString &) {
        if (use)
            setError(QStringLiteral("Couldn't reach an HDHomeRun at that address."));
    }, true);
}

void Backend::clearProblem()
{
    if (!m_streamProblem.isEmpty()) {
        m_streamProblem.clear();
        emit streamProblemChanged();
    }
}

void Backend::explainFailure(int id)
{
    const Channel *c = m_channels.find(id);
    if (!onTuner() || !c)
        return;
    // The tuner gives its reason in a header. Only the header is wanted, so hang up right after.
    QNetworkRequest request{QUrl(c->url)};
    request.setTransferTimeout(10s);
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::metaDataChanged, reply, [reply] {
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, session = m_session] {
        reply->deleteLater();
        if (session != m_session)
            return;
        const QString problem = Hdhr::streamProblem(reply->rawHeader("X-HDHomeRun-Error"), m_tuner.tuners);
        if (problem != m_streamProblem) {
            m_streamProblem = problem;
            emit streamProblemChanged();
        }
    });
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

void Backend::setVolume(int v) // turning it up or down also ends muting
{
    m_settings.setValue("volume", qBound(0, v, 100));
    m_settings.setValue("muted", false);
    emit volumeChanged();
}

void Backend::setMuted(bool v)
{
    m_settings.setValue("muted", v);
    emit volumeChanged();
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

void Backend::get(const QUrl &url, Handler ok, Failure fail, bool anySession)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Zapframe/" APP_VERSION));
    request.setTransferTimeout(45s);
    QNetworkReply *reply = m_net.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, anySession, session = m_session, ok, fail] {
        reply->deleteLater();
        if (session != m_session && !anySession)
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
            m_settings.remove("favourites");
            m_settings.remove("recent");
            m_settings.remove("hidden");
            forgetReminders(QStringLiteral("iptv"));
            m_settings.setValue("idsServer", a.server);
        }
        clearChannels();
        enterSource(QStringLiteral("iptv"));
        m_settings.setValue("source", m_source);
        m_account = a;
        m_settings.setValue("account/server", a.server);
        m_settings.setValue("account/user", a.user);
        m_settings.setValue("account/password", a.password);
        m_settings.setValue("account/epgUrl", a.epgUrl);
        saveSettings();
        QFile::remove(guideCachePath());
        emit accountChanged();
        emit sourceChanged();
        reload();
    }, [this](const QString &why) { setBusy(false); setError(why); });
}

void Backend::logout()
{
    m_account = {};
    m_settings.remove("account");
    forgetReminders(QStringLiteral("iptv"));
    saveSettings();
    if (m_source == u"iptv") {
        QFile::remove(guideCachePath());
        leaveSource();
    }
    emit accountChanged();
}

void Backend::openPlaylist(const QString &address, const QString &epgUrl)
{
    const QList<QUrl> addresses = M3u::candidates(address);
    if (addresses.isEmpty())
        return setError(QStringLiteral("Enter the playlist's address, such as https://example.com/list.m3u"));
    if (!epgUrl.trimmed().isEmpty() && M3u::candidates(epgUrl).isEmpty())
        return setError(QStringLiteral("That guide address doesn't look right."));
    ++m_session;
    setError({});
    setBusy(true);
    tryPlaylist(addresses, epgUrl.trimmed());
}

void Backend::tryPlaylist(QList<QUrl> addresses, const QString &epgUrl)
{
    const QUrl url = addresses.takeFirst();
    get(url, [this, url, epgUrl](const QByteArray &data) {
        readPlaylist(data, url, [this, url, epgUrl](const M3u::Playlist &playlist) {
            if (const QString problem = playlistProblem(playlist); !problem.isEmpty()) {
                setBusy(false);
                return setError(problem);
            }
            const QString address = url.toString(QUrl::FullyEncoded);
            if (address != m_playlistUrl) { // another list, other channels
                m_settings.remove("playlist/favourites");
                m_settings.remove("playlist/recent");
                m_settings.remove("playlist/hidden");
                forgetReminders(QStringLiteral("m3u"));
            }
            m_playlistUrl = address;
            m_playlistEpg = epgUrl;
            clearChannels();
            enterSource(QStringLiteral("m3u"));
            m_settings.setValue("source", m_source);
            m_settings.setValue("playlist/url", m_playlistUrl);
            m_settings.setValue("playlist/epgUrl", m_playlistEpg);
            saveSettings();
            QFile::remove(guideCachePath());
            emit accountChanged();
            emit sourceChanged();
            usePlaylist(playlist);
            m_guideTimer.start();
        });
    }, [this, addresses, epgUrl](const QString &why) {
        if (!addresses.isEmpty())
            return tryPlaylist(addresses, epgUrl); // typed without http or https
        setBusy(false);
        setError(why);
    });
}

void Backend::removePlaylist()
{
    m_playlistUrl.clear();
    m_playlistEpg.clear();
    m_playlistGuide.clear();
    m_settings.remove("playlist");
    forgetReminders(QStringLiteral("m3u"));
    saveSettings();
    if (m_source == u"m3u") {
        QFile::remove(guideCachePath());
        leaveSource();
    }
    emit accountChanged();
}

// Providers' lists can run to tens of megabytes, so they are read off the main thread.
void Backend::readPlaylist(const QByteArray &data, const QUrl &base, std::function<void(const M3u::Playlist &)> done)
{
    using Watcher = QFutureWatcher<M3u::Playlist>;
    auto *watcher = new Watcher(this);
    connect(watcher, &Watcher::finished, this, [this, watcher, done, session = m_session] {
        watcher->deleteLater();
        if (session == m_session)
            done(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run([data, base] { return M3u::parse(Epg::gunzip(data), base); }));
}

QString Backend::playlistProblem(const M3u::Playlist &playlist)
{
    return !playlist.valid ? QStringLiteral("There is no M3U playlist at that address.")
        : playlist.channels.isEmpty() ? QStringLiteral("That playlist has no live channels.") : QString();
}

void Backend::usePlaylist(const M3u::Playlist &playlist)
{
    m_playlistGuide = playlist.guideUrl;
    m_categories.clear();
    for (const Category &c : playlist.categories)
        m_categories << QVariantMap{{"id", c.id}, {"name", c.name}};
    emit categoriesChanged();
    setChannels(playlist.channels, playlistProblem(playlist));
    loadGuide();
}

void Backend::reload()
{
    if (!has(m_source))
        return;
    ++m_session;
    setError({});
    setBusy(true);
    QFile cache(guideCachePath());
    if (!m_haveGuide && cache.open(QFile::ReadOnly))
        applyGuide(cache.readAll(), true);
    loadChannels();
    if (m_source != u"m3u")
        loadGuide(); // a playlist may name its guide, so that one waits
    m_guideTimer.start();
}

void Backend::setChannels(const QList<Channel> &channels, const QString &ifEmpty)
{
    setBusy(false);
    if (channels.isEmpty())
        return setError(ifEmpty);
    m_channels.setChannels(channels);
    planRecordings();
    emit ready();
}

void Backend::loadChannels()
{
    const Failure failed = [this](const QString &why) { setBusy(false); setError(why); };
    if (onTuner()) {
        const auto unreachable = [this](const QString &) {
            setBusy(false);
            m_tunerLost = true;
            setError(QStringLiteral("Couldn't reach the HDHomeRun. Check that it is on and on this network."));
            m_finder.search(); // it may have a new address
        };
        get(QUrl(m_tuner.baseUrl + u"/lineup.json"), [this](const QByteArray &data) {
            m_tunerLost = false;
            const QList<Channel> list = Hdhr::parseLineup(data);
            m_categories.clear();
            const auto has = [&](const QString &id) {
                return std::any_of(list.begin(), list.end(), [&](const Channel &c) { return c.categories.contains(id); });
            };
            if (has(QStringLiteral("hd")))
                m_categories << QVariantMap{{"id", "hd"}, {"name", "HD"}};
            if (has(QStringLiteral("box")))
                m_categories << QVariantMap{{"id", "box"}, {"name", "HDHomeRun Favourites"}};
            emit categoriesChanged();
            setChannels(list, QStringLiteral("The HDHomeRun has no channels. Run a channel scan on its own web page first."));
        }, unreachable);
        return;
    }
    if (m_source == u"m3u") {
        const QUrl url(m_playlistUrl);
        get(url, [this, url](const QByteArray &data) {
            readPlaylist(data, url, [this](const M3u::Playlist &playlist) {
                if (const QString problem = playlistProblem(playlist); !problem.isEmpty()) {
                    setBusy(false);
                    return setError(problem);
                }
                usePlaylist(playlist);
            });
        }, failed);
        return;
    }
    get(Xtream::apiUrl(m_account, "get_live_categories"), [this](const QByteArray &data) {
        m_categories.clear();
        for (const Category &c : Xtream::parseCategories(data))
            m_categories << QVariantMap{{"id", c.id}, {"name", c.name}};
        emit categoriesChanged();
    }, [](const QString &) {}); // the channel request reports any problem
    get(Xtream::apiUrl(m_account, "get_live_streams"), [this](const QByteArray &data) {
        setChannels(Xtream::parseChannels(data), QStringLiteral("The server didn't return any live channels."));
    }, failed);
}

void Backend::loadGuide()
{
    if (!m_haveGuide) {
        m_guideStatus = QStringLiteral("Loading guide…");
        emit guideChanged();
    }
    if (onTuner()) {
        // The key for the guide service changes, so ask the tuner for it every time.
        get(QUrl(m_tuner.baseUrl + u"/discover.json"), [this](const QByteArray &data) {
            const Hdhr::Device tuner = Hdhr::parseDevice(data, m_tuner.baseUrl);
            if (!tuner.isValid() || tuner.auth.isEmpty())
                return guideFailed();
            saveTuner(tuner);
            loadTunerGuide(true);
        }, [this](const QString &) { guideFailed(); });
        return;
    }
    QUrl url = Xtream::epgUrl(m_account);
    if (m_source == u"m3u") {
        const QList<QUrl> own = M3u::candidates(m_playlistEpg.isEmpty() ? m_playlistGuide : m_playlistEpg);
        if (own.isEmpty()) {
            m_guideStatus = QStringLiteral("This playlist has no guide");
            emit guideChanged();
            return;
        }
        url = own.first();
    }
    get(url, [this](const QByteArray &data) { applyGuide(data, false); },
        [this](const QString &) { guideFailed(); });
}

void Backend::loadTunerGuide(bool full)
{
    get(Hdhr::guideUrl(m_tuner, full), [this](const QByteArray &data) { applyGuide(data, false); },
        [this, full](const QString &) {
            if (full)
                loadTunerGuide(false); // not every tuner is entitled to the long guide
            else
                guideFailed();
        });
}

void Backend::guideFailed()
{
    m_guideStatus = m_haveGuide ? QStringLiteral("Couldn't update the guide; showing the last copy")
                                : QStringLiteral("The guide couldn't be loaded");
    emit guideChanged();
}

void Backend::applyGuide(const QByteArray &data, bool fromCache)
{
    using Watcher = QFutureWatcher<Listing>;
    auto *watcher = new Watcher(this);
    connect(watcher, &Watcher::finished, this,
            [this, watcher, data, fromCache, session = m_session] {
        watcher->deleteLater();
        if (session != m_session)
            return;
        const Listing listing = watcher->result();
        if (listing.guide.isEmpty()) {
            if (!fromCache) {
                m_guideStatus = QStringLiteral("The guide has no programmes");
                emit guideChanged();
            }
            return;
        }
        m_channels.setGuide(listing);
        m_haveGuide = true;
        ++m_guideRevision;
        m_guideStatus = QStringLiteral("Guide covers %1 channels").arg(listing.guide.size());
        emit guideChanged();
        planRecordings();
        if (!fromCache) {
            QSaveFile file(guideCachePath());
            if (file.open(QFile::WriteOnly)) {
                file.write(data);
                file.commit();
            }
        }
    });
    watcher->setFuture(QtConcurrent::run([data, tuner = onTuner()] {
        const QByteArray plain = Epg::gunzip(data);
        return tuner ? Hdhr::parseGuide(plain) : Epg::parseListing(plain);
    }));
}

QString Backend::guideCachePath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir().mkpath(dir);
    return dir + (onTuner() ? "/guide-hdhomerun.xml" : m_source == u"m3u" ? "/guide-playlist.xml" : "/guide.xml");
}

void Backend::saveIds(const char *name, const QList<int> &ids)
{
    QStringList out;
    for (int id : ids)
        out << QString::number(id);
    m_settings.setValue(key(name), out.join(u','));
}

QList<int> Backend::loadIds(const char *name) const
{
    // QSettings splits unquoted commas into a list, so accept either form.
    QList<int> out;
    for (const QString &s : m_settings.value(key(name)).toStringList().join(u',').split(u',', Qt::SkipEmptyParts))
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

void Backend::toggleHidden(int id)
{
    if (!m_hidden.remove(id))
        m_hidden.insert(id);
    saveIds("hidden", m_hidden.values());
    m_channels.setHidden(m_hidden);
    emit hiddenChanged();
}

void Backend::showAllChannels()
{
    m_hidden.clear();
    saveIds("hidden", {});
    m_channels.setHidden(m_hidden);
    emit hiddenChanged();
}

int Backend::hiddenCount() const // of the channels that still exist
{
    return int(std::count_if(m_hidden.begin(), m_hidden.end(), [this](int id) { return m_channels.find(id); }));
}

QVariantList Backend::allChannels() const
{
    QVariantList out;
    for (const Channel &c : m_channels.all())
        out << QVariantMap{{"id", c.id}, {"num", c.number}, {"name", c.name}, {"logo", c.logo}};
    return out;
}

QVariantList Backend::search(const QString &text) const
{
    QVariantList out;
    for (const ChannelModel::Hit &hit : m_channels.search(text, QDateTime::currentSecsSinceEpoch())) {
        const Channel *c = m_channels.find(hit.channel);
        QVariantMap map{{"id", c->id}, {"num", c->number}, {"name", c->name}, {"logo", c->logo}, {"source", m_source}, {"start", hit.programme.start}};
        if (hit.programme.start) {
            map["title"] = hit.programme.title;
            map["subtitle"] = Epg::episodeLine(hit.programme);
            map["desc"] = hit.programme.desc;
            map["stop"] = hit.programme.stop;
            map["film"] = Library::isFilm(hit.programme);
        }
        out << map;
    }
    return out;
}

static QVariantMap pack(const Reminder &r)
{
    return {{"id", r.channel}, {"num", r.number}, {"name", r.name}, {"logo", r.logo}, {"source", r.source}, {"title", r.title},
            {"subtitle", r.subtitle}, {"desc", r.desc}, {"start", r.start}, {"stop", r.stop}};
}

QVariantList Backend::reminders() const
{
    QVariantList out;
    for (const Reminder &r : m_reminders)
        out << pack(r);
    return out;
}

bool Backend::hasReminder(const QString &source, int id, double start) const
{
    return std::any_of(m_reminders.begin(), m_reminders.end(), [&](const Reminder &r) { return r.is(source, id, qint64(start)); });
}

void Backend::toggleReminder(const QString &source, int id, double start)
{
    if (!m_reminders.removeIf([&](const Reminder &r) { return r.is(source, id, qint64(start)); })) {
        const Channel *c = source == m_source ? m_channels.find(id) : nullptr;
        if (!c)
            return;
        const QList<Programme> list = m_channels.programmes(id);
        const int at = Epg::indexAt(list, qint64(start));
        if (at < 0)
            return;
        const Programme &p = list[at];
        Reminders::add(m_reminders, {m_source, id, p.start, p.stop, c->number, c->name, c->logo, p.title, Epg::episodeLine(p), p.desc});
    }
    saveReminders();
}

void Backend::saveReminders()
{
    m_settings.setValue("reminders", Reminders::save(m_reminders));
    emit remindersChanged();
}

QString Backend::recordingsFolder() const
{
    if (recordingsPlace() == 2)
        return share("recordings").value("address").toString();
    const QString other = m_settings.value("recordings/folder").toString();
    return other.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/Zapframe" : other;
}

void Backend::placeRecordings()
{
    const QVariantMap s = recordingsPlace() == 2 ? share("recordings") : QVariantMap{};
    const auto m = Recorder::margins(recordingsMargin());
    m_recorder.setSettings({recordingsFolder(), s.value("user").toString(), s.value("password").toString(),
                            QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/unsaved-recordings", m.first, m.second, markCommercials(), 20000, convertRecordings()});
}

void Backend::takeRecorderSettings()
{
    if (!hasRecorder())
        return;
    bool news = false;
    const QVariantMap mine{{"margin", recordingsMargin()}, {"markCommercials", markCommercials()}, {"convert", convertRecordings()}};
    for (auto it = mine.begin(); it != mine.end(); ++it) {
        QVariant theirs = m_remote.setting(it.key()).toVariant();
        if (!theirs.convert(it->metaType()) || theirs == *it) // one from before the setting doesn't say
            continue;
        m_settings.setValue("recordings/" + it.key(), theirs);
        news = true;
    }
    if (news) {
        placeRecordings();
        emit preferencesChanged();
    }
}

Session::Stream Backend::stream(int id) const
{
    const QString agent = userAgent(id);
    return {streamUrl(id, false), streamUrl(id, true), agent.isEmpty() ? "Zapframe/" APP_VERSION : agent.toUtf8(), referrer(id).toUtf8()};
}

void Backend::planRecordings()
{
    if (!m_channels.all().isEmpty())
        m_recorder.plan(m_source, m_channels.all(), [this](int id) { return m_channels.programmes(id); }, [this](int id) { return stream(id); });
}

Programme Backend::programmeAt(int id, qint64 start) const
{
    const QList<Programme> list = m_channels.programmes(id);
    const int at = Epg::indexAt(list, start);
    return at < 0 ? Programme{} : list[at];
}

void Backend::record(int id, double start)
{
    const Channel *c = m_channels.find(id);
    if (!c)
        return;
    Recording r;
    r.source = m_source;
    r.channel = id;
    r.number = c->number;
    r.name = c->name;
    r.stream = stream(id);
    r.programme = programmeAt(id, qint64(start));
    if (!r.programme.start) {
        r.programme.start = QDateTime::currentSecsSinceEpoch();
        r.programme.stop = r.programme.start + 7200;
        r.programme.title = c->name;
    }
    add(r, false, false);
}

void Backend::recordSeries(int id, double start, bool onlyNew)
{
    const Channel *c = m_channels.find(id);
    Recording r;
    r.programme = programmeAt(id, qint64(start));
    if (!c || r.programme.title.isEmpty())
        return;
    r.source = m_source;
    r.channel = id;
    r.number = c->number;
    r.name = c->name;
    r.stream = stream(id);
    add(r, true, onlyNew);
}

void Backend::add(const Recording &r, bool every, bool onlyNew)
{
    if (hasRecorder()) {
        QJsonObject o = r.toJson();
        for (const char *own : {"url", "alternate", "userAgent", "referrer"}) // it has these itself
            o.remove(QLatin1String(own));
        o["every"] = every;
        o["onlyNew"] = onlyNew;
        return m_remote.post(QStringLiteral("/record"), o, telling());
    }
    m_recorder.add(r); // this one in any case
    if (every) {
        m_recorder.addSeries({{}, r.programme.title, r.source, r.channel, onlyNew});
        planRecordings();
    }
}

Remote::Done Backend::telling()
{
    return [this](const QString &problem) {
        if (!problem.isEmpty())
            emit notice(m_remote.name().isEmpty() ? QStringLiteral("Recorder") : m_remote.name(), problem);
    };
}

const Recording *Backend::findRecording(const QString &id) const
{
    const Recording *r = m_remote.find(id);
    return r ? r : m_recorder.find(id);
}

void Backend::stopRecording(const QString &id)
{
    if (m_remote.find(id))
        m_remote.post(QStringLiteral("/stop"), {{"id", id}}, telling());
    else
        m_recorder.stop(id);
}

void Backend::deleteRecording(const QString &id)
{
    if (m_remote.find(id))
        m_remote.post(QStringLiteral("/delete"), {{"id", id}}, telling());
    else
        m_recorder.remove(id, true);
}

void Backend::keepPosition(const QString &id, double seconds)
{
    if (m_remote.find(id))
        m_remote.post(QStringLiteral("/position"), {{"id", id}, {"seconds", int(seconds)}});
    else
        m_recorder.setPosition(id, int(seconds));
}

void Backend::removeSeries(const QString &id)
{
    for (const Series &s : m_remote.series())
        if (s.id == id)
            return m_remote.post(QStringLiteral("/series/remove"), {{"id", id}}, telling());
    m_recorder.removeSeries(id);
}

QString Backend::recorderInfo() const
{
    if (!hasRecorder())
        return {};
    const QString name = m_remote.name().isEmpty() ? QStringLiteral("The recorder") : m_remote.name();
    if (m_remote.refused())
        return name + QStringLiteral(" doesn't know this device any more. Disconnect, then add it again.");
    if (!m_remote.reached())
        return name + QStringLiteral(" can't be reached at ") + QUrl(m_remote.address()).host();
    const qint64 room = m_remote.freeSpace();
    return room < 0 ? name : name + QStringLiteral(", %1 GB free").arg(room / 1000000000);
}

void Backend::addRecorder(const QString &typed, const QString &code)
{
    const QString address = Remote::normaliseAddress(typed);
    if (address.isEmpty())
        return emit notice(QStringLiteral("Add a Recorder"), QStringLiteral("That isn't an address. It looks like 192.168.1.10 or a name."));
    m_remote.pair(address, code, [this, address](const QString &problem, const QString &token) {
        if (!problem.isEmpty())
            return emit notice(QStringLiteral("Add a Recorder"), problem);
        m_settings.setValue("recorder/address", address);
        m_settings.setValue("recorder/token", token);
        saveSettings();
        m_remote.use(address, token);
        emit recorderAdded(QUrl(address).host());
    });
}

void Backend::sendSources()
{
    QJsonObject o;
    if (hasAccount())
        o["iptv"] = QJsonObject{{"server", m_account.server}, {"user", m_account.user}, {"password", m_account.password}, {"epgUrl", m_account.epgUrl}};
    if (hasPlaylist())
        o["m3u"] = QJsonObject{{"url", m_playlistUrl}, {"epgUrl", m_playlistEpg}};
    if (hasTuner())
        o["hdhr"] = QJsonObject{{"address", m_tuner.baseUrl}};
    m_remote.post(QStringLiteral("/sources"), o, [this](const QString &problem) {
        telling()(problem);
        if (problem.isEmpty())
            QTimer::singleShot(8s, &m_remote, &Remote::refresh); // by then it has looked at them
    });
}

void Backend::removeRecorder()
{
    m_remote.post(QStringLiteral("/unpair"), {}); // if it can't be reached it keeps a token that nobody has
    m_settings.remove("recorder");
    saveSettings();
    m_remote.use({}, {});
}

QString Backend::recordingAt(const QString &source, int id, double start) const
{
    for (const Recording &r : m_remote.recordings())
        if (r.source == source && r.channel == id && r.programme.start == qint64(start) && (r.state == Recording::Planned || r.active()))
            return r.id;
    const Recording *r = m_recorder.find(source, id, qint64(start));
    return r ? r->id : QString();
}

QString Backend::recordingOn(const QString &source, int id) const
{
    for (const auto *list : {&m_remote.recordings(), &m_recorder.recordings()})
        for (const Recording &r : *list)
            if (r.state == Recording::Running && r.source == source && r.channel == id)
                return r.id;
    return {};
}

QString Backend::seriesOf(const QString &source, int id, const QString &title) const
{
    for (const auto *list : {&m_remote.series(), &m_recorder.series()})
        for (const Series &s : *list)
            if (s.source == source && (!s.channel || s.channel == id) && !s.title.compare(title, Qt::CaseInsensitive))
                return s.id;
    return {};
}

QString Backend::recordingConflict(int id, double start) const
{
    if (!onTuner() || m_tuner.tuners <= 0)
        return {};
    const Programme p = programmeAt(id, qint64(start));
    const auto &s = m_recorder.settings();
    const QList<Recording> &list = hasRecorder() ? m_remote.recordings() : m_recorder.recordings();
    for (const Recording &r : list) // the same channel needs no other tuner
        if ((r.state == Recording::Planned || r.state == Recording::Running) && r.source == m_source && r.channel == id
            && r.programme.start - s.before <= p.start && r.programme.stop + s.after >= p.stop)
            return {};
    const int busy = Recorder::busy(list, m_source, p.start - s.before, p.stop + s.after, s.before, s.after);
    return busy < m_tuner.tuners ? QString() : m_tuner.tuners == 1 ? QStringLiteral("The tuner is already recording something else then.")
                                                                   : QStringLiteral("All %1 tuners are already recording then.").arg(m_tuner.tuners);
}

QVariantMap Backend::recording(const QString &id) const
{
    const Recording *r = findRecording(id);
    return r ? describe(*r) : QVariantMap();
}

QVariantMap Backend::describe(const Recording &one) const
{
    const Recording *r = &one;
    const Programme &p = r->programme;
    QVariantList breaks;
    for (const auto &[from, to] : r->breaks)
        breaks << QVariantMap{{"from", from}, {"to", to}};
    static const char *const states[] = {"planned", "running", "finishing", "waiting", "done", "failed"};
    return {{"id", r->id}, {"source", r->source}, {"channel", r->channel}, {"num", r->number}, {"name", r->name}, {"title", p.title},
            {"subtitle", Epg::episodeLine(p)}, {"desc", p.desc}, {"start", p.start}, {"stop", p.stop}, {"film", Library::isFilm(p)},
            {"image", p.image.isEmpty() ? p.poster : p.image}, {"state", states[r->state]}, {"problem", r->problem}, {"size", r->size},
            {"began", r->began}, {"ended", r->ended}, {"position", r->position}, {"series", r->series}, {"path", r->path}, {"breaks", breaks}, {"scanned", r->scanned}, {"remote", m_remote.find(r->id) != nullptr}};
}

QVariantList Backend::recordings() const
{
    QVariantList out;
    QList<const Recording *> all;
    for (const auto *list : {&m_recorder.recordings(), &m_remote.recordings()})
        for (const Recording &r : *list)
            all << &r;
    std::stable_sort(all.begin(), all.end(), [](const Recording *a, const Recording *b) { return a->programme.start > b->programme.start; });
    for (const Recording *r : std::as_const(all))
        out << describe(*r);
    return out;
}

QVariantList Backend::series() const
{
    QVariantList out;
    for (const auto &[rules, list] : {std::pair{&m_recorder.series(), &m_recorder.recordings()}, {&m_remote.series(), &m_remote.recordings()}})
    for (const Series &s : *rules) {
        const Channel *c = s.source == m_source ? m_channels.find(s.channel) : nullptr;
        int planned = 0;
        for (const Recording &r : *list)
            planned += r.series == s.id && r.state == Recording::Planned;
        out << QVariantMap{{"id", s.id}, {"title", s.title}, {"source", s.source}, {"onlyNew", s.onlyNew}, {"planned", planned},
                           {"num", c ? c->number : QString()}, {"name", c ? c->name : QString()}};
    }
    return out;
}

QVariantMap Backend::recordingFile(const QString &id) const
{
    if (const Recording *r = m_remote.find(id)) {
        if (r->state == Recording::Planned || r->state == Recording::Failed)
            return {};
        return {{"address", m_remote.address()}, {"user", ""}, {"password", m_remote.token()}, {"path", QString("recordings/" + id + "/video." + r->kind)}, {"growing", r->state == Recording::Running}};
    }
    const Recording *r = m_recorder.find(id);
    if (!r || r->state == Recording::Planned)
        return {};
    const auto &s = m_recorder.settings();
    if (!r->spare.isEmpty() && r->base <= 0) // on this device until the library is back
        return {{"address", QFileInfo(r->spare).path()}, {"user", ""}, {"password", ""}, {"path", QFileInfo(r->spare).fileName()}, {"growing", r->state == Recording::Running}};
    const QString path = r->state == Recording::Done ? r->video() : r->temporary;
    if (path.isEmpty() || r->state == Recording::Failed)
        return {};
    return {{"address", s.address}, {"user", s.user}, {"password", s.password}, {"path", path}, {"growing", r->state == Recording::Running}};
}

void Backend::forgetReminders(const QString &source)
{
    m_recorder.forget(source);
    if (m_reminders.removeIf([&](const Reminder &r) { return r.source == source; }))
        saveReminders();
}

void Backend::checkReminders()
{
    const qsizetype before = m_reminders.size();
    const QList<Reminder> due = Reminders::takeDue(m_reminders, QDateTime::currentSecsSinceEpoch());
    if (m_reminders.size() != before)
        saveReminders();
    for (const Reminder &r : due)
        emit reminderDue(pack(r));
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
    QVariantMap map{{"id", c->id}, {"num", c->number}, {"name", c->name}, {"logo", c->logo},
                    {"favourite", m_favourites.contains(id)}};
    const QList<Programme> list = m_channels.programmes(id);
    const qint64 t = QDateTime::currentSecsSinceEpoch();
    const auto pack = [](const Programme &p) {
        return QVariantMap{{"title", p.title}, {"subtitle", Epg::episodeLine(p)}, {"desc", p.desc},
                           {"start", p.start}, {"stop", p.stop}, {"film", Library::isFilm(p)}};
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
    const Channel *c = m_channels.find(id);
    if (!c)
        return {};
    if (!c->url.isEmpty())
        return alternate ? QUrl() : QUrl(c->url);
    const bool ts = (format() == u"ts") != alternate;
    return Xtream::streamUrl(m_account, id, ts ? QStringLiteral("ts") : QStringLiteral("m3u8"));
}

QString Backend::userAgent(int id) const
{
    const Channel *c = m_channels.find(id);
    return c ? c->userAgent : QString();
}

QString Backend::referrer(int id) const
{
    const Channel *c = m_channels.find(id);
    return c ? c->referrer : QString();
}

QVariantList Backend::programmes(int id, double from, double to) const
{
    QVariantList out;
    for (const Programme &p : m_channels.programmes(id)) {
        if (p.start >= to)
            break;
        if (p.stop > from)
            out << QVariantMap{{"title", p.title}, {"subtitle", Epg::episodeLine(p)}, {"desc", p.desc},
                               {"start", p.start}, {"stop", p.stop}, {"film", Library::isFilm(p)}};
    }
    return out;
}
