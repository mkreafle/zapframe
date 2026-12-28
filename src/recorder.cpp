#include "recorder.h"
#include "convert.h"
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QThread>
#include <QUuid>
#include <algorithm>

using namespace std::chrono_literals;

QJsonObject Series::toJson() const { return {{"id", id}, {"title", title}, {"source", source}, {"channel", channel}, {"onlyNew", onlyNew}}; }
Series Series::fromJson(const QJsonObject &o)
{
    return {o.value(u"id").toString(), o.value(u"title").toString(), o.value(u"source").toString(), o.value(u"channel").toInt(), o.value(u"onlyNew").toBool()};
}

static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }
static QString place(const QString &source, int channel, qint64 start) { return QStringLiteral("%1 %2 %3").arg(source).arg(channel).arg(start); }
static QString newId() { return QUuid::createUuid().toString(QUuid::WithoutBraces).left(13); }

// One recording at work, on a thread of its own because storage can be slow.
struct Recorder::Job
{
    Recording r;
    Settings settings;
    std::shared_ptr<Session> session; // belongs to the main thread
    std::shared_ptr<Tape> tape;
    bool live = false; // otherwise it only has to be put away
    qint64 from = 0;
    std::unique_ptr<QThread> thread;
    std::atomic_bool enough = false, abort = false;
    std::atomic<qint64> size = 0;
    QMutex lock;
    QString problem, spareNow; // with the lock
    qint64 baseNow = -1;

    void say(const QString &what) { QMutexLocker l(&lock); problem = what; }

    std::shared_ptr<Storage> library(QString *why = nullptr) { return Storage::open(settings.address, settings.user, settings.password, why); }

    void copy()
    {
        std::shared_ptr<Storage> storage;
        std::unique_ptr<StorageFile> file;
        qint64 at = 0; // in the file
        qint64 written = -1; // of the temporary file, once it could be opened
        qint64 checked = -1; // where the free space was looked at last
        bool local = !r.spare.isEmpty(); // once there, everything that follows goes there too
        QElapsedTimer failing;
        QByteArray buffer(1 << 20, Qt::Uninitialized);
        qint64 have = 0;
        qint64 offset = from, until = -1;
        // Players do better with a file that begins with a whole picture, and some hang without one.
        if (const qint64 key = tape->nextKey(offset, 12000, enough); key > offset && !tape->tables(key).isEmpty())
            offset = key;
        QByteArray head = tape->tables(offset);

        const auto openFile = [&] {
            if (local) {
                QDir().mkpath(settings.spare);
                if (r.spare.isEmpty()) {
                    r.spare = settings.spare + u'/' + r.id + u".ts";
                    r.base = written;
                    QMutexLocker l(&lock);
                    spareNow = r.spare;
                    baseNow = r.base;
                }
                storage = Storage::open(settings.spare, {}, {});
                file = storage ? storage->open(r.id + u".ts", Storage::Append) : nullptr;
            } else {
                QString why;
                storage = library(&why);
                if (!storage)
                    return say(why);
                storage->makePath(QStringLiteral(".zapframe-recording"));
                // Media servers must not pick up what isn't finished.
                for (const QString &ignore : {QStringLiteral(".zapframe-recording/.ignore"), QStringLiteral(".zapframe-recording/.plexignore")})
                    if (!storage->exists(ignore))
                        storage->writeAll(ignore, ignore.endsWith(u".plexignore") ? "*\n" : "");
                file = storage->open(r.temporary, Storage::Append);
            }
            // On this device other things need room too, and a full disk is worse than a short recording.
            if (file)
                at = file->size();
            if (at < 0)
                file.reset();
            else if (!local && file)
                written = at;
            if (file) {
                size = at + (local ? qMax<qint64>(r.base, 0) : 0); // with what was there before a restart
                return;
            }
            say(QStringLiteral("Zapframe can't write to the recordings folder."));
        };
        const auto put = [&](const char *data, qint64 n) {
            while (!abort) {
                if (!file)
                    openFile();
                if (file && (local || !Storage::isNetwork(settings.address)) && (checked < 0 || at - checked > (64 << 20))) {
                    checked = at;
                    if (const qint64 room = storage->freeSpace(); room >= 0 && room < (qint64(1) << 30)) {
                        say(QStringLiteral("There is no room left for the recording."));
                        return false;
                    }
                }
                if (file && file->write(at, data, n)) {
                    at += n;
                    if (!local)
                        written = at;
                    size += n;
                    failing.invalidate();
                    say(local ? QStringLiteral("The recordings folder can't be reached. The recording is kept on this device until it is back.") : QString());
                    return true;
                }
                file.reset();
                if (!failing.isValid())
                    failing.start();
                // The tape holds the stream for a while, but not for ever.
                if (!local && failing.elapsed() > settings.patience) {
                    local = true;
                    failing.invalidate();
                    continue;
                }
                if (local && failing.elapsed() > 5000) {
                    say(QStringLiteral("There is no room left for the recording."));
                    return false;
                }
                QThread::msleep(1000);
            }
            return false;
        };
        std::atomic_bool never = false;
        if (!head.isEmpty() && !put(head.constData(), head.size()))
            return;
        for (;;) {
            if (abort)
                return;
            const bool last = enough;
            if (last && until < 0)
                until = tape->end();
            if (last && offset >= until)
                break;
            const qint64 n = tape->read(offset, buffer.data() + have, buffer.size() - have, offset, last ? never : enough);
            if (n < 0) { // the storage was too slow for too long: there is a gap
                offset = tape->begin();
                continue;
            }
            offset += n;
            have += n;
            if (have >= buffer.size() / 2 || (n == 0 && have)) {
                if (!put(buffer.constData(), have))
                    return;
                have = 0;
            } else if (n == 0 && !last) {
                QThread::msleep(20);
            }
        }
        if (have)
            put(buffer.constData(), have);
    }

    static QByteArray fetch(const QString &address)
    {
        const QUrl url(address);
        if (!Feed::handles(url))
            return {};
        QNetworkAccessManager net;
        QNetworkRequest q(url);
        q.setTransferTimeout(20s);
        QNetworkReply *reply = net.get(q);
        QEventLoop loop;
        connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        const QByteArray data = reply->error() ? QByteArray() : reply->read(20 << 20);
        delete reply;
        const bool image = data.startsWith("\xff\xd8") || data.startsWith("\x89PNG") || (data.startsWith("RIFF") && data.mid(8, 4) == "WEBP");
        return image ? data : QByteArray();
    }
    static QString extension(const QByteArray &image) { return image.startsWith("\x89PNG") ? QStringLiteral(".png") : image.startsWith("RIFF") ? QStringLiteral(".webp") : QStringLiteral(".jpg"); }

    // From the working folder into the library, with everything that goes next to it.
    bool putAway()
    {
        QString why;
        const auto storage = library(&why);
        if (!storage) {
            say(why);
            return false;
        }
        const auto failed = [&] { say(QStringLiteral("Zapframe can't write to the recordings folder.")); return false; };
        if (!r.spare.isEmpty() && QFile::exists(r.spare)) {
            QFile from(r.spare);
            storage->makePath(QStringLiteral(".zapframe-recording"));
            const auto to = storage->open(r.temporary, Storage::Append);
            if (!from.open(QIODevice::ReadOnly) || !to)
                return failed();
            // An earlier try may have got part of the way; it is written over.
            if (to->size() < 0)
                return failed();
            const qint64 base = r.base >= 0 ? r.base : to->size();
            r.base = base;
            for (qint64 at = 0; !from.atEnd();) {
                if (abort)
                    return false;
                const QByteArray part = from.read(4 << 20);
                if (part.isEmpty() || !to->write(base + at, part.constData(), part.size()))
                    return failed();
                at += part.size();
            }
        }
        if (!storage->exists(r.temporary)) {
            say(QStringLiteral("Nothing was received from the channel."));
            r.state = Recording::Failed;
            return true;
        }
        const Programme &p = r.programme;
        const QString wanted = Library::path(p);
        const QString folder = wanted.left(wanted.lastIndexOf(u'/'));
        if (!storage->makePath(folder))
            return failed();
        QString path = wanted;
        const auto taken = [&] { return storage->exists(path + u".ts") || storage->exists(path + u".mp4") || storage->exists(path + u".mkv"); };
        for (int n = 2; taken(); ++n)
            path = wanted + QStringLiteral(" (%1)").arg(n);
        if (!storage->rename(r.temporary, path + u".ts"))
            return failed();
        r.path = path;
        if (const auto f = storage->open(path + u".ts", Storage::Read))
            r.size = f->size();
        if (!r.spare.isEmpty())
            QFile::remove(r.spare);
        r.spare.clear();
        // What follows is nice to have; the recording is safe.
        storage->writeAll(path + u".nfo", Library::nfo(r));
        const QString show = Library::showFolder(p);
        const auto picture = [&](const QString &url, const QString &name) {
            for (const char *e : {".jpg", ".png", ".webp"})
                if (storage->exists(name + QLatin1String(e)))
                    return;
            if (const QByteArray image = url.isEmpty() ? QByteArray() : fetch(url); !image.isEmpty())
                storage->writeAll(name + extension(image), image);
        };
        if (show.isEmpty()) {
            picture(p.poster.isEmpty() ? p.image : p.poster, folder + u"/poster");
            if (!p.poster.isEmpty())
                picture(p.image, folder + u"/fanart");
        } else {
            if (!storage->exists(show + u"/tvshow.nfo"))
                storage->writeAll(show + u"/tvshow.nfo", Library::showNfo(p));
            picture(p.poster.isEmpty() ? p.image : p.poster, show + u"/poster");
            picture(p.image.isEmpty() ? p.poster : p.image, path + u"-thumb");
        }
        r.state = Recording::Done;
        r.finished = now();
        say({});
        return true;
    }
};

// What is left to do with a finished recording: commercials, another kind of file. One recording at a time and only
// with what the computer has to spare.
struct Recorder::Scan
{
    enum Task { Marks, Convert, Tidy } task = Marks;
    QString id;
    std::atomic_bool stop = false, watched = false;
    bool reached = false; // the file, that is
    AdBreaks::Result result;
    Convert::Result converted;
    qint64 size = 0;
    std::unique_ptr<QThread> thread;
    ~Scan()
    {
        stop = true;
        if (thread)
            thread->wait();
    }
    bool untilFree() // false if it is to stop
    {
        while (watched && !stop)
            QThread::msleep(200);
        return !stop;
    }
    // The new file goes next to the old one, which is deleted only after the plan names the new one.
    void convert(Storage &storage, StorageFile &file, const Recording &r)
    {
        const QString temporary = u".zapframe-recording/" + r.id;
        const qint64 size = file.size(), left = storage.freeSpace();
        converted.state = Convert::Result::Failed;
        if (size <= 0 || (left >= 0 && left < size + (1ll << 30)) || !storage.makePath(QStringLiteral(".zapframe-recording")))
            return;
        converted = Convert::run(file, [&](const QString &kind) { return std::shared_ptr<StorageFile>(storage.open(temporary + u'.' + kind, Storage::Write)); }, stop);
        if (converted.extension.isEmpty())
            return;
        const QString made = temporary + u'.' + converted.extension, place = r.path + u'.' + converted.extension;
        const auto good = [&](const QString &path) {
            const auto f = storage.open(path, Storage::Read);
            this->size = f ? f->size() : 0;
            if (f)
                f->settle();
            return f && Convert::check(*f, converted);
        };
        if (converted.state == Convert::Result::Done && (!good(made) || !untilFree()))
            converted.state = Convert::Result::Failed;
        // It is there already if Zapframe was ended right after this the last time.
        if (converted.state == Convert::Result::Done && !storage.rename(made, place) && !(storage.exists(place) && good(place)))
            converted.state = Convert::Result::Failed;
        if (storage.exists(made))
            storage.remove(made);
    }
};

void Recorder::scanNext()
{
    if (m_scan)
        m_scan->watched = m_watched && m_watched(m_scan->id);
    if (m_scan || now() < m_scanAt)
        return;
    const auto watched = [this](const Recording &r) { return m_watched && m_watched(r.id); };
    const Recording *next = nullptr;
    Scan::Task task = Scan::Marks;
    for (const Recording &r : std::as_const(m_list)) {
        if (r.state != Recording::Done)
            continue;
        if (!r.old.isEmpty() && !watched(r))
            task = Scan::Tidy;
        else if (m_settings.markBreaks && !r.scanned)
            task = Scan::Marks;
        else if (m_settings.convert && r.convert && m_misses.value(r.id) < 3 && !watched(r))
            task = Scan::Convert;
        else
            continue;
        next = &r;
        break;
    }
    if (!next)
        return;
    m_scan = std::make_unique<Scan>();
    m_scan->id = next->id;
    m_scan->task = task;
    m_scan->thread.reset(QThread::create([s = m_scan.get(), r = *next, set = m_settings] {
        const auto storage = Storage::open(set.address, set.user, set.password);
        const auto file = storage ? storage->open(r.video(), Storage::Read) : nullptr;
        s->reached = bool(file);
        if (!file)
            return;
        if (s->task == Scan::Convert)
            return s->convert(*storage, *file, r);
        if (s->task == Scan::Tidy) {
            const QString old = r.path + u'.' + r.old;
            s->reached = file->size() > 0 && (!storage->exists(old) || storage->remove(old));
            return;
        }
        s->result = AdBreaks::scan(*file, s->stop);
        if (s->stop || s->result.breaks.isEmpty())
            return;
        storage->writeAll(r.path + u".edl", AdBreaks::edl(s->result));
        storage->writeAll(r.path + u".txt", AdBreaks::frames(s->result));
    }));
    connect(m_scan->thread.get(), &QThread::finished, this, [this, s = m_scan.get()] {
        if (m_scan.get() != s)
            return;
        const auto done = std::move(m_scan);
        Recording *r = get(done->id);
        if (!done->reached)
            m_scanAt = now() + 300; // perhaps the storage is back then
        else if (!r || done->stop)
            return;
        else if (done->task == Scan::Marks) {
            r->scanned = true;
            r->breaks = done->result.breaks;
        } else if (done->task == Scan::Tidy) {
            r->old.clear();
        } else if (done->converted.state == Convert::Result::Done) {
            r->old = std::exchange(r->kind, done->converted.extension);
            r->size = done->size;
            r->convert = false;
            r->problem.clear();
            save(); // before the old one goes
            emit converted(r->id);
        } else if (done->converted.state == Convert::Result::Unfit) {
            r->convert = false;
            r->problem = QStringLiteral("This stays a TS file, because its format changes in the middle or isn't known.");
            emit converted(r->id);
        } else {
            ++m_misses[r->id];
            m_scanAt = now() + 300;
            r->problem = QStringLiteral("This couldn't be converted and is still a TS file. There may be too little space, or Zapframe can't write to the recordings folder.");
            emit converted(r->id);
        }
        if (done->reached)
            changedLater();
    });
    m_scan->thread->start(QThread::IdlePriority);
}

Recorder::Recorder(const QString &file, QObject *parent) : QObject(parent), m_file(file)
{
    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        for (const QJsonValue &v : o.value(u"recordings").toArray())
            if (Recording r = Recording::fromJson(v.toObject()); !r.id.isEmpty())
                m_list << r;
        for (const QJsonValue &v : o.value(u"series").toArray())
            if (Series s = Series::fromJson(v.toObject()); !s.id.isEmpty() && !s.title.isEmpty())
                m_series << s;
        for (const QJsonValue &v : o.value(u"recorded").toArray())
            m_known << v.toString();
    }
    for (Recording &r : m_list) // Zapframe was closed in the middle
        if (r.state == Recording::Finishing)
            r.state = Recording::Waiting;
    m_save.setSingleShot(true);
    m_save.setInterval(200);
    m_save.callOnTimeout(this, &Recorder::save);
    m_tick.callOnTimeout(this, &Recorder::tick);
    m_tick.start(1000);
}

Recorder::~Recorder()
{
    m_scan.reset();
    // What is running stays marked as running, and goes on in the same file if Zapframe is back in time.
    for (const auto &job : std::as_const(m_jobs)) {
        job->thread->disconnect(this);
        job->enough = job->abort = true;
        if (job->session)
            job->session->tape()->wake();
    }
    for (const auto &job : std::as_const(m_jobs)) {
        job->thread->wait();
        if (Recording *r = get(job->r.id)) {
            r->spare = job->r.spare;
            r->base = job->r.base;
            r->size = job->size;
        }
    }
    save();
}

std::pair<int, int> Recorder::margins(int choice)
{
    static constexpr std::pair<int, int> all[] = {{0, 0}, {60, 180}, {120, 300}, {300, 900}};
    return all[qBound(0, choice, 3)];
}

void Recorder::setSettings(const Settings &s)
{
    m_settings = s;
    m_retryAt = 0;
}

void Recorder::save()
{
    m_save.stop();
    QJsonArray list, series;
    for (const Recording &r : std::as_const(m_list))
        list << r.toJson();
    for (const Series &s : std::as_const(m_series))
        series << s.toJson();
    QDir().mkpath(QFileInfo(m_file).path());
    QSaveFile f(m_file);
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.setPermissions(QFile::ReadOwner | QFile::WriteOwner); // stream addresses hold the login
    f.write(QJsonDocument(QJsonObject{{"recordings", list}, {"series", series}, {"recorded", QJsonArray::fromStringList(m_known)}}).toJson(QJsonDocument::Compact));
    f.commit();
}

void Recorder::remember(const QString &key)
{
    if (!key.isEmpty() && !m_known.contains(key))
        m_known << key;
}

void Recorder::changedLater()
{
    m_save.start();
    emit changed();
}

Recording *Recorder::get(const QString &id)
{
    const auto it = std::find_if(m_list.begin(), m_list.end(), [&](const Recording &r) { return r.id == id; });
    return it == m_list.end() ? nullptr : &*it;
}
const Recording *Recorder::find(const QString &id) const { return const_cast<Recorder *>(this)->get(id); }

const Recording *Recorder::find(const QString &source, int channel, qint64 start) const
{
    for (const Recording &r : m_list)
        if (r.source == source && r.channel == channel && r.programme.start == start && (r.state == Recording::Planned || r.active()))
            return &r;
    return nullptr;
}

QString Recorder::add(Recording r)
{
    if (const Recording *known = find(r.source, r.channel, r.programme.start))
        return known->id;
    r.id = newId();
    r.state = Recording::Planned;
    const QString id = r.id;
    m_list.insert(std::upper_bound(m_list.begin(), m_list.end(), r, [](const Recording &a, const Recording &b) { return a.programme.start < b.programme.start; }), r);
    changedLater();
    QTimer::singleShot(0, this, &Recorder::tick);
    return id;
}

void Recorder::stop(const QString &id)
{
    Recording *r = get(id);
    if (!r)
        return;
    if (const auto job = m_jobs.value(id)) {
        job->enough = true;
        if (job->session)
            job->session->tape()->wake();
    } else if (r->state == Recording::Planned) {
        // One from a series would be planned again right away.
        if (!r->series.isEmpty()) {
            remember(place(r->source, r->channel, r->programme.start));
            remember(Library::episodeKey(r->programme));
        }
        m_list.removeIf([&](const Recording &x) { return x.id == id; });
        changedLater();
    }
}

void Recorder::remove(const QString &id, bool files)
{
    Recording *r = get(id);
    if (!r || m_jobs.contains(id))
        return;
    if (m_scan && m_scan->id == id)
        m_scan.reset(); // lets go of the file
    const Recording gone = *r;
    m_list.removeIf([&](const Recording &x) { return x.id == id; });
    if (!gone.spare.isEmpty())
        QFile::remove(gone.spare);
    if (files && (!gone.path.isEmpty() || !gone.temporary.isEmpty())) {
        QThread *t = QThread::create([gone, s = m_settings] {
            const auto storage = Storage::open(s.address, s.user, s.password);
            if (!storage)
                return;
            if (gone.state != Recording::Done)
                storage->remove(gone.temporary);
            if (gone.path.isEmpty())
                return;
            // Only what was made for this recording. Folders go once nothing else is in them.
            const int slash = gone.path.lastIndexOf(u'/');
            const QString folder = gone.path.left(slash), base = gone.path.mid(slash + 1);
            for (const QString &f : storage->list(folder))
                if (f.startsWith(base + u'.') || f.startsWith(base + u"-thumb."))
                    storage->remove(folder + u'/' + f);
            const auto left = [&](const QString &where) {
                QStringList l = storage->list(where);
                l.removeIf([](const QString &f) { return f == u"tvshow.nfo" || f.startsWith(u"poster.") || f.startsWith(u"fanart."); });
                return l;
            };
            for (QString where = folder; where.contains(u'/') && left(where).isEmpty(); where = where.left(where.lastIndexOf(u'/'))) {
                for (const QString &f : storage->list(where))
                    storage->remove(where + u'/' + f);
                storage->remove(where);
            }
        });
        connect(t, &QThread::finished, t, &QObject::deleteLater);
        t->start();
    }
    changedLater();
}

void Recorder::setPosition(const QString &id, int seconds)
{
    if (Recording *r = get(id); r && r->position != seconds) {
        r->position = seconds;
        changedLater();
    }
}

void Recorder::addSeries(Series s)
{
    for (const Series &x : std::as_const(m_series))
        if (x.title == s.title && x.source == s.source && x.channel == s.channel)
            return;
    s.id = newId();
    m_series << s;
    changedLater();
}

void Recorder::removeSeries(const QString &id)
{
    m_series.removeIf([&](const Series &s) { return s.id == id; });
    m_list.removeIf([&](const Recording &r) { return r.series == id && r.state == Recording::Planned; });
    changedLater();
}

void Recorder::plan(const QString &source, const QList<Channel> &channels, const std::function<QList<Programme>(int)> &guide, const std::function<Session::Stream(int)> &stream)
{
    const qint64 t = now();
    bool news = false;
    // Programmes move, and stream addresses change with the login or the tuner.
    for (Recording &r : m_list) {
        if (r.source != source || r.state != Recording::Planned)
            continue;
        if (const Session::Stream s = stream(r.channel); !s.url.isEmpty())
            r.stream = s;
        const QList<Programme> list = guide(r.channel);
        const QString key = Library::episodeKey(r.programme);
        const Programme *best = nullptr;
        for (const Programme &p : list)
            if (p.title == r.programme.title && p.stop > t && qAbs(p.start - r.programme.start) <= 3 * 3600 && (key.isEmpty() ? p.start == r.programme.start : Library::episodeKey(p) == key)
                && (!best || qAbs(p.start - r.programme.start) < qAbs(best->start - r.programme.start)))
                best = &p;
        if (best && (best->start != r.programme.start || best->stop != r.programme.stop)) {
            r.programme = *best;
            news = true;
        }
    }
    for (const Series &s : std::as_const(m_series)) {
        if (s.source != source)
            continue;
        QStringList planned;
        for (const Recording &r : std::as_const(m_list))
            if (r.state != Recording::Failed)
                planned << Library::episodeKey(r.programme);
        for (const Channel &c : channels) {
            if (s.channel && c.id != s.channel)
                continue;
            for (const Programme &p : guide(c.id)) {
                if (p.stop <= t + 60 || p.title.compare(s.title, Qt::CaseInsensitive) || (s.onlyNew && !p.fresh))
                    continue;
                const QString key = Library::episodeKey(p);
                if (m_known.contains(place(source, c.id, p.start)) || (!key.isEmpty() && m_known.contains(key)) || (!key.isEmpty() && planned.contains(key)) || find(source, c.id, p.start))
                    continue;
                Recording r;
                r.source = source;
                r.channel = c.id;
                r.number = c.number;
                r.name = c.name;
                r.stream = stream(c.id);
                r.programme = p;
                r.series = s.id;
                add(r);
                planned << key;
            }
        }
    }
    if (news) {
        std::stable_sort(m_list.begin(), m_list.end(), [](const Recording &a, const Recording &b) { return a.programme.start < b.programme.start; });
        changedLater();
    }
}

void Recorder::forget(const QString &source)
{
    m_list.removeIf([&](const Recording &r) { return r.source == source && r.state == Recording::Planned; });
    m_series.removeIf([&](const Series &s) { return s.source == source; });
    changedLater();
}

int Recorder::busy(const QList<Recording> &all, const QString &source, qint64 from, qint64 to, int before, int after)
{
    // The most at any one time: that is always when one of them begins.
    const auto begins = [&](const Recording &r) { return r.programme.start - before; };
    const auto ends = [&](const Recording &r) { return r.programme.stop + after; };
    QList<const Recording *> list;
    for (const Recording &r : all)
        if (r.source == source && (r.state == Recording::Planned || r.state == Recording::Running) && begins(r) < to && ends(r) > from)
            list << &r;
    qsizetype most = 0;
    for (const Recording *a : std::as_const(list)) {
        QSet<int> channels;
        for (const Recording *b : std::as_const(list))
            if (const qint64 t = qMax(from, begins(*a)); begins(*b) <= t && ends(*b) > t)
                channels << b->channel;
        most = qMax(most, channels.size());
    }
    return int(most);
}

void Recorder::begin(Recording &r)
{
    const auto job = std::make_shared<Job>();
    const qint64 t = now();
    const bool over = r.state == Recording::Waiting || t >= r.programme.stop + m_settings.after;
    if (!over) {
        // A part that is still on the tape of somebody watching it is included.
        job->session = Session::open(r.stream, {}, 128 << 20);
        const auto &tape = job->session->tape();
        const qint64 want = (r.programme.start - m_settings.before) * 1000;
        const bool again = r.state == Recording::Running;
        job->from = tape->end() > tape->begin() && !again ? tape->startAt(qMax(want, tape->beginTime())) : tape->end();
        if (job->session->unsuitable()) {
            r.state = Recording::Failed;
            r.problem = QStringLiteral("This channel's kind of stream can't be recorded.");
            r.ended = t;
            remember(place(r.source, r.channel, r.programme.start));
            changedLater();
            emit finished(r.id);
            return;
        }
        connect(job->session.get(), &Session::refused, this, [this, id = r.id] {
            if (Recording *r = get(id); r && m_jobs.contains(id)) {
                r->problem = QStringLiteral("This channel's kind of stream can't be recorded.");
                stop(id);
            }
        });
        if (!r.began)
            r.began = t;
        if (r.temporary.isEmpty())
            r.temporary = u".zapframe-recording/" + r.id + u".ts";
        r.state = Recording::Running;
        job->live = true;
        job->tape = tape;
    } else {
        r.state = Recording::Finishing;
    }
    job->r = r;
    job->size = r.size;
    job->spareNow = r.spare;
    job->baseNow = r.base;
    job->settings = m_settings;
    job->thread.reset(QThread::create([this, job = job.get()] {
        if (job->live) {
            job->copy();
            job->r.size = job->size;
            // The tuner is free again, however long putting it away takes.
            QMetaObject::invokeMethod(this, [this, id = job->r.id] {
                if (const auto j = m_jobs.value(id); j && j->session) {
                    j->session.reset();
                    if (Recording *r = get(id))
                        r->state = Recording::Finishing;
                    changedLater();
                }
            }, Qt::QueuedConnection);
        }
        if (!job->abort) {
            job->r.ended = job->r.ended ? job->r.ended : now();
            job->r.state = Recording::Finishing;
            if (!job->putAway() && !job->abort)
                job->r.state = Recording::Waiting;
        }
    }));
    connect(job->thread.get(), &QThread::finished, this, [this, id = r.id] { jobDone(id); });
    m_jobs.insert(r.id, job);
    job->thread->start();
    changedLater();
    if (!over)
        emit started(r.id);
}

void Recorder::jobDone(const QString &id)
{
    const auto job = m_jobs.take(id);
    Recording *r = get(id);
    if (!job || !r)
        return;
    const QString said = r->problem;
    const Programme p = r->programme;
    const int position = r->position;
    *r = job->r;
    r->position = position;
    r->programme = p;
    r->problem = job->problem.isEmpty() ? r->state == Recording::Failed ? said : QString() : job->problem;
    if (r->state == Recording::Failed && !said.isEmpty())
        r->problem = QString(said).remove(QStringLiteral(" Trying again."));
    // A series doesn't record it again. One that failed is taken from a later showing.
    if (!r->series.isEmpty() && r->state != Recording::Waiting)
        remember(place(r->source, r->channel, p.start));
    if (r->state == Recording::Done) {
        remember(Library::episodeKey(p));
        r->convert = m_settings.convert;
    }
    if (r->state == Recording::Waiting)
        m_retryAt = now() + 60;
    changedLater();
    if (r->state != Recording::Waiting)
        emit finished(id);
}

void Recorder::tick()
{
    if (m_settings.address.isEmpty())
        return;
    const qint64 t = now();
    bool news = false;
    QStringList due;
    for (Recording &r : m_list) {
        if (const auto job = m_jobs.value(r.id)) {
            if (r.state == Recording::Running) {
                if (t >= r.programme.stop + m_settings.after && !job->enough)
                    stop(r.id);
                if (job->enough)
                    r.state = Recording::Finishing;
                r.size = job->size;
                QMutexLocker l(&job->lock);
                if (r.spare != job->spareNow) {
                    r.spare = job->spareNow;
                    r.base = job->baseNow;
                }
                const QString problem = !job->problem.isEmpty() ? job->problem
                    : job->session && job->session->waiting() ? job->session->lastStatus() == 503 ? QStringLiteral("All tuners or connections are in use. Trying again.")
                                                                                  : QStringLiteral("The channel isn't responding. Trying again.")
                    : r.problem.endsWith(u"Trying again.") ? QString() : r.problem;
                news |= problem != r.problem;
                r.problem = problem;
            }
            continue;
        }
        if (r.state == Recording::Planned && t >= r.programme.stop) {
            r.state = Recording::Failed;
            r.problem = QStringLiteral("Zapframe wasn't running at the time.");
            news = true;
            QMetaObject::invokeMethod(this, [this, id = r.id] { emit finished(id); }, Qt::QueuedConnection);
        } else if ((r.state == Recording::Planned && t >= r.programme.start - m_settings.before) || r.state == Recording::Running || (r.state == Recording::Waiting && t >= m_retryAt)) {
            due << r.id;
        }
    }
    scanNext();
    for (const QString &id : std::as_const(due))
        if (Recording *r = get(id))
            begin(*r);
    if (news)
        changedLater();
    else if (!m_jobs.isEmpty())
        emit changed(); // sizes
}
