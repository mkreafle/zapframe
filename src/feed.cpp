#include "feed.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <utility>

Hls::List Hls::parse(const QByteArray &data, const QUrl &base)
{
    List l;
    const QList<QByteArray> lines = data.split('\n');
    if (lines.isEmpty() || !lines[0].trimmed().startsWith("#EXTM3U"))
        return l;
    l.valid = true;
    qint64 number = 0, best = -1, bandwidth = -1;
    double seconds = 0;
    static const QRegularExpression bits(QStringLiteral("[:,]BANDWIDTH=(\\d+)"));
    static const QRegularExpression ownSound(QStringLiteral("TYPE=AUDIO.*URI="));
    for (const QByteArray &raw : lines) {
        const QByteArray s = raw.trimmed();
        if (s.startsWith("#EXT-X-MEDIA-SEQUENCE:"))
            number = s.mid(22).toLongLong();
        else if (s.startsWith("#EXT-X-TARGETDURATION:"))
            l.target = qBound(1.0, s.mid(22).toDouble(), 60.0);
        else if (s.startsWith("#EXTINF:"))
            seconds = s.mid(8).split(',')[0].toDouble();
        else if (s.startsWith("#EXT-X-STREAM-INF:"))
            bandwidth = bits.match(QString::fromUtf8(s)).captured(1).toLongLong();
        else if (s == "#EXT-X-ENDLIST")
            l.ended = true;
        else if (s.startsWith("#EXT-X-MAP") || s.startsWith("#EXT-X-BYTERANGE") || (s.startsWith("#EXT-X-KEY") && !s.contains("METHOD=NONE"))
                 || (s.startsWith("#EXT-X-MEDIA:") && ownSound.match(QString::fromUtf8(s)).hasMatch()))
            l.plain = false;
        else if (!s.isEmpty() && !s.startsWith('#')) {
            const QUrl url = base.resolved(QUrl(QString::fromUtf8(s)));
            if (bandwidth >= 0) {
                if (bandwidth > best) {
                    best = bandwidth;
                    l.variant = url;
                }
                bandwidth = -1;
            } else {
                l.segments << Segment{number++, url, seconds};
            }
        }
    }
    return l;
}

class Feed::Worker : public QObject
{
public:
    explicit Worker(Feed *feed) : m_feed(feed) {}

    void begin(int serial, std::shared_ptr<Tape> tape, const QUrl &url, const QByteArray &userAgent, const QByteArray &referrer)
    {
        halt();
        if (!m_net) {
            m_net = new QNetworkAccessManager(this);
            m_check = new QTimer(this);
            m_check->callOnTimeout(this, [this] {
                if (m_last.elapsed() > (m_got ? 25000 : 45000)) // some servers only start encoding when a channel is opened
                    fail(0);
            });
            m_poll = new QTimer(this);
            m_poll->setSingleShot(true);
            m_poll->callOnTimeout(this, [this] { getList(); });
        }
        m_serial = serial;
        m_tape = std::move(tape);
        m_agent = userAgent;
        m_referrer = referrer;
        m_got = false;
        m_list.clear();
        m_wanted.clear();
        m_next = -1;
        m_last.start();
        m_check->start(1000);
        open(url);
    }
    void halt()
    {
        if (m_check) {
            m_check->stop();
            m_poll->stop();
        }
        if (QNetworkReply *r = std::exchange(m_reply, nullptr)) {
            r->disconnect(this);
            r->abort();
            r->deleteLater();
        }
        m_tape.reset();
    }

private:
    QNetworkReply *get(const QUrl &url)
    {
        QNetworkRequest q(url);
        q.setRawHeader("User-Agent", m_agent);
        if (!m_referrer.isEmpty())
            q.setRawHeader("Referer", m_referrer);
        q.setRawHeader("Accept-Encoding", "identity");
        q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        q.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
        q.setMaximumRedirectsAllowed(8);
        m_reply = m_net->get(q);
        return m_reply;
    }
    static int status(QNetworkReply *r) { return r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(); }
    void done(QNetworkReply *r)
    {
        r->deleteLater();
        if (m_reply == r)
            m_reply = nullptr;
    }
    void fail(int status)
    {
        halt();
        QMetaObject::invokeMethod(m_feed, [f = m_feed, n = m_serial, status] { if (f->m_serial == n) emit f->lost(status); });
    }
    void refuse()
    {
        halt();
        QMetaObject::invokeMethod(m_feed, [f = m_feed, n = m_serial] { if (f->m_serial == n) emit f->unsuitable(); });
    }
    void append(const QByteArray &data)
    {
        m_last.restart();
        m_got = true;
        m_tape->append(data.constData(), data.size(), QDateTime::currentMSecsSinceEpoch());
    }

    // The first bytes tell whether this is the channel itself or a list of its parts.
    void open(const QUrl &url)
    {
        QNetworkReply *r = get(url);
        connect(r, &QNetworkReply::readyRead, this, [this, r] {
            if (m_got)
                return append(r->readAll());
            if (status(r) >= 400)
                return;
            const QByteArray head = r->peek(1024);
            if (head.trimmed().startsWith("#EXTM3U")) {
                r->disconnect(this);
                const auto whole = [this, r] {
                    const QByteArray data = r->readAll();
                    const int code = r->error() ? status(r) : 0;
                    const QUrl base = r->url();
                    const bool bad = r->error();
                    done(r);
                    if (bad)
                        return fail(code);
                    m_list = base;
                    takeList(data);
                };
                if (r->isFinished())
                    return whole();
                connect(r, &QNetworkReply::finished, this, whole);
                return;
            }
            if (head.size() < 2 * Tape::kPacket && !r->isFinished())
                return;
            // A length means a file rather than a live channel, and other formats can't be cut anywhere.
            if (r->header(QNetworkRequest::ContentLengthHeader).toLongLong() > 0 || !isTransport(head))
                return refuse();
            append(r->readAll());
        });
        connect(r, &QNetworkReply::finished, this, [this, r] {
            const int code = status(r);
            done(r);
            fail(code);
        });
    }
    static bool isTransport(const QByteArray &b)
    {
        for (int i = 0; i < Tape::kPacket && i + Tape::kPacket < b.size(); ++i)
            if (b[i] == 0x47 && b[i + Tape::kPacket] == 0x47)
                return true;
        return false;
    }

    void getList()
    {
        QNetworkReply *r = get(m_list);
        r->request();
        connect(r, &QNetworkReply::finished, this, [this, r] {
            const QByteArray data = r->readAll();
            const int code = status(r);
            const bool bad = r->error();
            if (!bad)
                m_list = r->url();
            done(r);
            if (bad) {
                if (++m_misses > 3)
                    return fail(code);
                return m_poll->start(1000);
            }
            m_misses = 0;
            takeList(data);
        });
    }
    void takeList(const QByteArray &data)
    {
        const Hls::List l = Hls::parse(data, m_list);
        if (!l.valid)
            return fail(0);
        if (!l.plain)
            return refuse();
        if (!l.variant.isEmpty()) {
            m_list = l.variant;
            return getList();
        }
        if (l.ended && m_next < 0)
            return refuse(); // a film, not a channel
        m_target = l.target;
        const qint64 newest = l.segments.isEmpty() ? -1 : l.segments.last().number;
        if (m_next < 0 || newest + 1 < m_next) // the start, or the server began counting again
            m_next = l.segments.isEmpty() ? -1 : l.segments[qMax(0, int(l.segments.size()) - 3)].number;
        for (const Hls::Segment &s : l.segments)
            if (s.number >= m_next) {
                m_wanted << s;
                m_next = s.number + 1;
            }
        m_ended = l.ended;
        next();
    }
    void next()
    {
        if (m_wanted.isEmpty())
            return m_ended ? fail(0) : m_poll->start(int(m_target * 500));
        const Hls::Segment s = m_wanted.takeFirst();
        QNetworkReply *r = get(s.url);
        auto checked = std::make_shared<bool>(m_got);
        connect(r, &QNetworkReply::readyRead, this, [this, r, checked] {
            if (status(r) >= 400)
                return;
            if (!*checked) {
                if (r->bytesAvailable() < 2 * Tape::kPacket)
                    return;
                if (!isTransport(r->peek(1024)))
                    return refuse();
                *checked = true;
            }
            append(r->readAll());
        });
        connect(r, &QNetworkReply::finished, this, [this, r] {
            const int code = status(r);
            const bool bad = r->error();
            done(r);
            if (bad && ++m_misses > 3)
                return fail(code);
            if (!bad)
                m_misses = 0;
            next();
        });
    }

    Feed *m_feed;
    int m_serial = 0;
    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    QTimer *m_check = nullptr, *m_poll = nullptr;
    std::shared_ptr<Tape> m_tape;
    QByteArray m_agent, m_referrer;
    QElapsedTimer m_last;
    bool m_got = false, m_ended = false;
    QUrl m_list;
    QList<Hls::Segment> m_wanted;
    qint64 m_next = -1;
    double m_target = 6;
    int m_misses = 0;
};

Feed::Feed(QObject *parent) : QObject(parent), m_worker(new Worker(this))
{
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
}

Feed::~Feed()
{
    ++m_serial;
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->halt(); }, Qt::BlockingQueuedConnection);
    m_thread.quit();
    m_thread.wait();
}

void Feed::start(std::shared_ptr<Tape> tape, const QUrl &url, const QByteArray &userAgent, const QByteArray &referrer)
{
    QMetaObject::invokeMethod(m_worker, [w = m_worker, n = ++m_serial, tape, url, userAgent, referrer] { w->begin(n, tape, url, userAgent, referrer); });
}

void Feed::stop()
{
    ++m_serial;
    QMetaObject::invokeMethod(m_worker, [w = m_worker] { w->halt(); });
}
