#include "server.h"
#include "storage.h"
#include <QNetworkInterface>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStorageInfo>
#include <QTcpSocket>
#include <QUuid>
#include <QtConcurrentRun>

static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }
static QString hash(const QByteArray &token) { return QString::fromLatin1(QCryptographicHash::hash(token, QCryptographicHash::Sha256).toHex()); }

struct Server::Connection : public QObject
{
    using QObject::QObject;
    QTcpSocket *socket = nullptr;
    QByteArray in;
    QTimer idle;
    bool busy = false, close = false;
    // A file on its way out
    std::shared_ptr<QFile> file;
    qint64 at = 0, end = 0;
};

Server::Server(const QString &config, const QString &recordings, QObject *parent)
    : QObject(parent), m_config(config), m_folder(recordings), m_recorder(config + "/recordings.json")
{
    QFile f(config + "/recorder.json");
    const QJsonObject o = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    m_id = o.value(u"id").toString(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_name = o.value(u"name").toString(qEnvironmentVariable("ZAPFRAME_NAME", QHostInfo::localHostName()));
    m_devices = o.value(u"devices").toObject();
    m_margin = qBound(0, o.value(u"margin").toInt(1), 3);
    m_marks = o.value(u"markCommercials").toBool(true);
    m_convert = o.value(u"convert").toBool();
    m_recorder.setWatched([this](const QString &id) { return now() - m_watched.value(id) < 600; });
    apply();
    const QJsonObject sources = o.value(u"sources").toObject();
    for (auto it = sources.begin(); it != sources.end(); ++it)
        addSource(it.key(), it->toObject());
    connect(&m_tcp, &QTcpServer::newConnection, this, &Server::accept);
    connect(&m_udp, &QUdpSocket::readyRead, this, [this] {
        while (m_udp.hasPendingDatagrams()) {
            QByteArray data(qMin<qint64>(m_udp.pendingDatagramSize(), 512), 0);
            QHostAddress from;
            quint16 port = 0;
            m_udp.readDatagram(data.data(), data.size(), &from, &port);
            if (data.startsWith("zapframe-recorder?"))
                m_udp.writeDatagram(QJsonDocument(QJsonObject{{"zapframeRecorder", 1}, {"id", m_id}, {"name", m_name}, {"port", int(m_tcp.serverPort())}}).toJson(QJsonDocument::Compact), from, port);
        }
    });
    connect(&m_recorder, &Recorder::converted, this, [this](const QString &id) {
        if (const auto *r = m_recorder.find(id))
            qInfo("%s: %s %s", r->problem.isEmpty() ? "Converted" : "Not converted", qUtf8Printable(r->programme.title), qUtf8Printable(r->problem));
    });
    connect(&m_recorder, &Recorder::started, this, [this](const QString &id) { if (const auto *r = m_recorder.find(id)) qInfo("Recording: %s", qUtf8Printable(r->programme.title)); });
    connect(&m_recorder, &Recorder::finished, this, [this](const QString &id) {
        if (const auto *r = m_recorder.find(id))
            qInfo("%s: %s %s", r->state == Recording::Done ? "Recorded" : "Failed", qUtf8Printable(r->programme.title), qUtf8Printable(r->problem));
    });
    save();
    newCode();
}

bool Server::listen(quint16 port, const QHostAddress &address)
{
    if (!m_tcp.listen(address, port))
        return false;
    if (port && !m_udp.bind(QHostAddress::AnyIPv4, port, QUdpSocket::ShareAddress))
        qWarning("Devices can't find this recorder by themselves; enter its address in Zapframe.");
    if (port && !away().isEmpty())
        qInfo("Away from home: %s", qUtf8Printable(away()));
    return true;
}

void Server::save()
{
    QJsonObject sources;
    for (const auto &[kind, s] : m_sources)
        sources[kind] = s->details();
    QDir().mkpath(m_config);
    QSaveFile f(m_config + "/recorder.json");
    if (!f.open(QIODevice::WriteOnly))
        return qWarning("The settings folder can't be written to.");
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // holds the logins
    f.write(QJsonDocument(QJsonObject{{"id", m_id}, {"name", m_name}, {"devices", m_devices}, {"margin", m_margin}, {"markCommercials", m_marks}, {"convert", m_convert}, {"sources", sources}}).toJson());
    f.commit();
}

void Server::apply()
{
    const auto m = Recorder::margins(m_margin);
    m_recorder.setSettings({m_folder, {}, {}, m_config + "/unsaved-recordings", m.first, m.second, m_marks, 20000, m_convert});
}

void Server::newCode()
{
    m_misses = 0;
    m_code = QStringLiteral("%1").arg(QRandomGenerator::system()->bounded(1000000), 6, 10, QLatin1Char('0'));
    qInfo("To add a device: Zapframe, Settings, Add a Recorder. Pairing code: %s", qPrintable(m_code));
}

QString Server::away() const
{
    // Set by hand if the container can't see Tailscale, or for a name.
    if (const QString given = qEnvironmentVariable("ZAPFRAME_ADDRESS"); !given.isEmpty())
        return given.contains(u"://") ? given : QStringLiteral("http://%1").arg(given) + (given.contains(u':') ? QString() : QStringLiteral(":%1").arg(m_tcp.serverPort()));
    for (const QNetworkInterface &i : QNetworkInterface::allInterfaces())
        if (i.name().startsWith(u"tailscale") && i.flags() & QNetworkInterface::IsUp)
            for (const QNetworkAddressEntry &e : i.addressEntries())
                if (e.ip().isInSubnet(QHostAddress(QStringLiteral("100.64.0.0")), 10))
                    return QStringLiteral("http://%1:%2").arg(e.ip().toString()).arg(m_tcp.serverPort());
    return {};
}

bool Server::known(const QByteArray &token) const { return !token.isEmpty() && m_devices.contains(hash(token)); }

void Server::addSource(const QString &kind, const QJsonObject &details)
{
    if (kind != u"iptv" && kind != u"m3u" && kind != u"hdhr")
        return;
    m_sources.erase(kind);
    auto s = std::make_unique<Source>(kind, details);
    connect(s.get(), &Source::updated, this, [this, p = s.get()] { plan(p); });
    m_sources[kind] = std::move(s);
}

void Server::plan(Source *s)
{
    if (!s->channels().all().isEmpty())
        m_recorder.plan(s->kind(), s->channels().all(), [s](int id) { return s->channels().programmes(id); }, [s](int id) { return s->stream(id); });
}

QJsonObject Server::state() const
{
    QJsonArray recordings, series;
    for (const Recording &r : m_recorder.recordings()) {
        QJsonObject o = r.toJson();
        for (const char *secret : {"url", "alternate", "userAgent", "referrer", "spare", "temporary"})
            o.remove(QLatin1String(secret));
        recordings << o;
    }
    for (const Series &s : m_recorder.series())
        series << s.toJson();
    QJsonObject sources;
    for (const auto &[kind, s] : m_sources)
        sources[kind] = QJsonObject{{"channels", int(s->channels().all().size())}, {"guide", s->hasGuide()}, {"tuners", s->tuners()}, {"problem", s->problem()}};
    // Whoever is paired may let others in, and put them out again.
    QJsonArray devices;
    for (auto it = m_devices.begin(); it != m_devices.end(); ++it)
        devices << QJsonObject{{"id", it.key().left(12)}, {"name", it->toString()}, {"you", it.key() == m_asking}};
    return {{"id", m_id}, {"name", m_name}, {"version", APP_VERSION}, {"away", away()}, {"code", m_code}, {"devices", devices}, {"recordings", recordings}, {"series", series}, {"sources", sources},
            {"margin", m_margin}, {"markCommercials", m_marks}, {"convert", m_convert}, {"free", QStorageInfo(m_folder).bytesAvailable()}, {"now", now()}};
}

Server::Reply Server::pair(const QJsonObject &o)
{
    // Six digits can't be guessed in five tries, and then there are other ones.
    if (now() < m_lockedUntil)
        return {429, {{"error", "Too many tries. Wait a minute, then use the new code."}}};
    if (o.value(u"code").toString().trimmed() != m_code) {
        if (++m_misses >= 5) {
            m_lockedUntil = now() + 60;
            newCode();
        }
        return {403, {{"error", "That isn't the code. A Zapframe that is paired already shows it in Settings, under Recorder, and so does the recorder's log."}}};
    }
    quint32 random[8];
    QRandomGenerator::system()->fillRange(random);
    const QByteArray token = QByteArray(reinterpret_cast<const char *>(random), sizeof random).toHex();
    const QString device = o.value(u"device").toString().left(60);
    m_devices[hash(token)] = device;
    save();
    qInfo("Paired with %s", qUtf8Printable(device));
    newCode();
    return {200, {{"token", QString::fromLatin1(token)}, {"id", m_id}, {"name", m_name}}};
}

Server::Reply Server::setSources(const QJsonObject &o)
{
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (it->isObject())
            addSource(it.key(), it->toObject());
        else if (it->isNull() && m_sources.erase(it.key()))
            m_recorder.forget(it.key());
    }
    save();
    return {200, state()};
}

Server::Reply Server::record(const QJsonObject &o)
{
    const Recording asked = Recording::fromJson(o); // only what is to be recorded is taken from it
    const auto it = m_sources.find(asked.source);
    if (it == m_sources.end())
        return {409, {{"error", "The recorder doesn't have this TV source yet. Send it from Zapframe's settings."}}};
    const Source &s = *it->second;
    const int id = s.match(asked.channel, asked.number, asked.name);
    if (!id)
        return {409, {{"error", s.problem().isEmpty() ? QStringLiteral("The recorder doesn't have this channel.") : s.problem()}}};
    const Channel *c = s.channels().find(id);
    Recording r;
    r.source = asked.source;
    r.channel = id;
    r.number = c->number;
    r.name = c->name;
    r.stream = s.stream(id);
    r.programme = asked.programme;
    // Its own guide may know more than the device did.
    const QList<Programme> list = s.channels().programmes(id);
    if (const int at = Epg::indexAt(list, asked.programme.start); at >= 0 && list[at].start == asked.programme.start && list[at].title == asked.programme.title)
        r.programme = list[at];
    if (r.programme.title.isEmpty() || r.programme.stop <= now() || r.programme.stop - r.programme.start > 86400)
        return {400, {{"error", "That programme can't be recorded."}}};
    m_recorder.add(r);
    if (o.value(u"every").toBool()) {
        m_recorder.addSeries({{}, r.programme.title, r.source, id, o.value(u"onlyNew").toBool()});
        plan(it->second.get());
    }
    return {200, state()};
}

Server::Reply Server::answer(const Request &q, const QHostAddress &)
{
    const bool post = q.method == "POST";
    if (q.path == "/" && !post)
        return {200, {}, page(), "text/html; charset=utf-8"};
    if (q.path == "/zapframe" && !post)
        return {200, {{"zapframeRecorder", 1}, {"id", m_id}, {"name", m_name}, {"version", APP_VERSION}}};
    const QJsonObject o = QJsonDocument::fromJson(q.body).object();
    if (q.path == "/pair" && post)
        return pair(o);
    if (!known(q.token))
        return {401, {{"error", "This device isn't paired with the recorder."}}};
    m_asking = hash(q.token);
    if (q.path == "/state" && !post)
        return {200, state()};
    if (!post)
        return {404, {{"error", "There is nothing here."}}};
    const QString id = o.value(u"id").toString();
    if (q.path == "/sources")
        return setSources(o);
    if (q.path == "/record")
        return record(o);
    if (q.path == "/stop")
        m_recorder.stop(id);
    else if (q.path == "/delete")
        m_recorder.remove(id, true);
    else if (q.path == "/position")
        m_recorder.setPosition(id, o.value(u"seconds").toInt());
    else if (q.path == "/series/remove")
        m_recorder.removeSeries(id);
    else if (q.path == "/settings") {
        m_margin = qBound(0, o.value(u"margin").toInt(m_margin), 3);
        m_marks = o.value(u"markCommercials").toBool(m_marks);
        m_convert = o.value(u"convert").toBool(m_convert);
        apply();
        save();
    } else if (q.path == "/unpair") {
        // Another device if one is named, otherwise the one that asks
        const QString id = o.value(u"device").toString();
        if (id.isEmpty()) {
            m_devices.remove(hash(q.token));
            save();
            return {200, {{"ok", true}}};
        }
        for (const QString &key : m_devices.keys())
            if (id.size() == 12 && key.startsWith(id))
                m_devices.remove(key);
        save();
    } else {
        return {404, {{"error", "There is nothing here."}}};
    }
    return {200, state()};
}

QByteArray Server::page() const // for the WebUI button in Unraid
{
    int planned = 0, running = 0;
    for (const Recording &r : m_recorder.recordings()) {
        planned += r.state == Recording::Planned;
        running += r.state == Recording::Running;
    }
    return QStringLiteral("<!doctype html><meta name=viewport content='width=device-width'><title>Zapframe Recorder</title>"
        "<style>body{background:#111418;color:#e1e2e8;font:18px/1.5 sans-serif;max-width:36em;margin:4em auto;padding:0 1em}h1{color:#a0cafd;font-weight:500}</style>"
        "<h1>Zapframe Recorder</h1><p>Version %1. %2 recording now, %3 scheduled, %4 paired.</p>"
        "<p>To add a device, open Zapframe on it and choose <b>Add a Recorder</b> in Settings. %5</p>")
        .arg(QStringLiteral(APP_VERSION)).arg(running).arg(planned).arg(m_devices.size())
        // Anybody on the network can open this page, so it only helps with the first device.
        .arg(m_devices.isEmpty() ? QStringLiteral("The pairing code is <b>%1</b>.").arg(m_code)
                                 : QStringLiteral("The pairing code is on every device that is paired already, under Settings, Recorder, Add Another Device, and in this container's log.")).toUtf8();
}

void Server::accept()
{
    while (QTcpSocket *s = m_tcp.nextPendingConnection()) {
        if (m_open >= 100) {
            s->abort();
            s->deleteLater();
            continue;
        }
        ++m_open;
        auto *c = new Connection(this);
        c->socket = s;
        s->setParent(c);
        c->idle.setInterval(60000);
        c->idle.callOnTimeout(s, &QTcpSocket::abort);
        c->idle.start();
        connect(c, &QObject::destroyed, this, [this] { --m_open; });
        connect(s, &QTcpSocket::disconnected, c, &QObject::deleteLater);
        connect(s, &QTcpSocket::readyRead, this, [this, c] {
            c->in += c->socket->readAll();
            c->idle.start();
            if (c->in.size() > (1 << 20))
                c->socket->abort();
            else
                handle(c);
        });
    }
}

static QByteArray head(int status, qint64 length, const QByteArray &type, const QByteArray &more = {})
{
    static const QHash<int, QByteArray> words{{200, "OK"}, {206, "Partial Content"}, {400, "Bad Request"}, {401, "Unauthorized"}, {403, "Forbidden"},
                                              {404, "Not Found"}, {409, "Conflict"}, {416, "Range Not Satisfiable"}, {429, "Too Many Requests"}};
    return "HTTP/1.1 " + QByteArray::number(status) + ' ' + words.value(status, "Error") + "\r\nContent-Length: " + QByteArray::number(length)
        + "\r\nContent-Type: " + type + "\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n" + more + "\r\n";
}

void Server::handle(Connection *c)
{
    while (!c->busy) {
        const qsizetype end = c->in.indexOf("\r\n\r\n");
        if (end < 0) {
            if (c->in.size() > 16384)
                c->socket->abort();
            return;
        }
        const QList<QByteArray> lines = c->in.left(end).split('\n');
        const QList<QByteArray> first = lines[0].trimmed().split(' ');
        Request q;
        q.method = first.value(0);
        q.path = first.value(1).split('?').first();
        qint64 length = 0;
        c->close = first.value(2) == "HTTP/1.0";
        for (const QByteArray &line : lines.mid(1)) {
            const qsizetype colon = line.indexOf(':');
            const QByteArray name = line.left(colon).trimmed().toLower(), value = line.mid(colon + 1).trimmed();
            if (name == "content-length")
                length = value.toLongLong();
            else if (name == "range")
                q.range = value;
            else if (name == "authorization" && value.startsWith("Bearer "))
                q.token = value.mid(7).trimmed();
            else if (name == "connection" && value.toLower() == "close")
                c->close = true;
            else if (name == "transfer-encoding")
                length = -1; // nobody needs it here
        }
        if (length < 0 || length > (1 << 19) || first.size() != 3) {
            c->socket->write(head(400, 0, "text/plain", "Connection: close\r\n"));
            c->socket->disconnectFromHost();
            return;
        }
        if (c->in.size() < end + 4 + length)
            return;
        q.body = c->in.mid(end + 4, length);
        c->in.remove(0, end + 4 + length);

        // /recordings/ID/video.ts. With the kind in it, nobody goes on reading in a converted file where the old one was.
        const QList<QByteArray> parts = q.path.split('/');
        if (parts.size() == 4 && parts[1] == "recordings" && parts[3].startsWith("video.") && known(q.token) && q.method != "POST") {
            const Recording *r = m_recorder.find(QString::fromLatin1(parts[2]));
            QString path;
            const QByteArray kind = parts[3].mid(6);
            if (r && kind != r->kind.toLatin1())
                r = nullptr;
            if (r)
                m_watched[r->id] = now();
            if (r && r->state == Recording::Done)
                path = m_folder + u'/' + r->video();
            else if (r && !r->spare.isEmpty() && r->base <= 0)
                path = r->spare;
            else if (r && !r->temporary.isEmpty() && r->state != Recording::Failed)
                path = m_folder + u'/' + r->temporary;
            sendFile(c, q, path, kind == "mp4" ? "video/mp4" : kind == "mkv" ? "video/x-matroska" : "video/mp2t", r ? r->id : QString());
            continue;
        }
        Reply a = answer(q, c->socket->peerAddress());
        if (a.type.isEmpty()) {
            a.type = "application/json";
            a.body = QJsonDocument(a.json).toJson(QJsonDocument::Compact);
        }
        c->socket->write(head(a.status, a.body.size(), a.type, c->close ? "Connection: close\r\n" : "") + (q.method == "HEAD" ? QByteArray() : a.body));
        if (c->close)
            return c->socket->disconnectFromHost();
    }
}

// The disk may belong to another computer and take its time, so reading happens elsewhere.
void Server::sendFile(Connection *c, const Request &q, const QString &path, const QByteArray &type, const QString &id)
{
    c->busy = true;
    const auto finish = [this, c] {
        c->busy = false;
        c->file.reset();
        if (c->close)
            c->socket->disconnectFromHost();
        else if (!c->in.isEmpty())
            handle(c);
    };
    struct Opened { std::shared_ptr<QFile> file; qint64 size = 0; };
    QtConcurrent::run([path] {
        Opened o{std::make_shared<QFile>(path)};
        if (path.isEmpty() || !o.file->open(QIODevice::ReadOnly | QIODevice::Unbuffered))
            o.file.reset();
        else
            o.size = o.file->size();
        return o;
    }).then(c, [=, this](const Opened &o) {
        if (!o.file) {
            c->socket->write(head(404, 0, "text/plain"));
            return finish();
        }
        qint64 from = 0, to = o.size - 1;
        const bool part = q.range.startsWith("bytes=");
        if (part) {
            const QList<QByteArray> ends = q.range.mid(6).split('-');
            if (ends.value(0).isEmpty())
                from = qMax<qint64>(0, o.size - ends.value(1).toLongLong());
            else {
                from = ends[0].toLongLong();
                if (!ends.value(1).isEmpty())
                    to = qMin(to, ends[1].toLongLong());
            }
        }
        const QByteArray size = QByteArray::number(o.size);
        if (part && (from < 0 || from > to)) {
            c->socket->write(head(416, 0, "text/plain", "Content-Range: bytes */" + size + "\r\n"));
            return finish();
        }
        c->socket->write(head(part ? 206 : 200, to - from + 1, type, "Accept-Ranges: bytes\r\n"
            + (part ? "Content-Range: bytes " + QByteArray::number(from) + '-' + QByteArray::number(to) + '/' + size + "\r\n" : QByteArray())));
        if (q.method == "HEAD" || to < from)
            return finish();
        c->file = o.file;
        c->at = from;
        c->end = to + 1;
        auto more = std::make_shared<std::function<void()>>();
        const std::weak_ptr<std::function<void()>> again = more;
        auto *wait = new QObject(c); // holds the function for as long as the file takes
        connect(wait, &QObject::destroyed, this, [more] {});
        *more = [=, this] {
            if (c->at >= c->end) {
                wait->deleteLater();
                return finish();
            }
            QtConcurrent::run([f = c->file, at = c->at, n = qMin<qint64>(1 << 20, c->end - c->at)] { return f->seek(at) ? f->read(n) : QByteArray(); })
                .then(c, [=, this](const QByteArray &data) {
                    if (data.isEmpty())
                        return c->socket->abort(); // shorter than promised
                    c->at += data.size();
                    m_watched[id] = now();
                    c->socket->write(data);
                    c->idle.start();
                    const auto next = [=] { if (const auto f = again.lock()) (*f)(); };
                    if (c->socket->bytesToWrite() < (2 << 20))
                        return next();
                    auto *once = new QObject(wait);
                    connect(c->socket, &QTcpSocket::bytesWritten, once, [=] {
                        c->idle.start();
                        if (c->socket->bytesToWrite() < (1 << 20)) {
                            delete once;
                            next();
                        }
                    });
                });
        };
        (*more)();
    });
}
