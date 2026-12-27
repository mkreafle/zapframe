#include "httpfile.h"
#include <QElapsedTimer>
#include <QHash>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QThread>
#include <QWaitCondition>
#include <list>

using namespace std::chrono_literals;

namespace {
// The network part lives on a thread of its own, because whoever reads can be any thread and just waits.
class HttpFile : public StorageFile
{
    struct Block {
        int serial;
        qint64 at, want;
        QByteArray data;
        bool done = false, failed = false;
    };

public:
    HttpFile(const QUrl &url, const QByteArray &token) : m_url(url), m_token(token)
    {
        m_worker.moveToThread(&m_thread);
        m_thread.start();
    }
    ~HttpFile() override
    {
        QMetaObject::invokeMethod(&m_worker, [this] {
            abort();
            delete m_net;
        }, Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    qint64 size() override
    {
        QMutexLocker l(&m_lock);
        if (m_size < 0 || m_sizeAge.elapsed() > 2000) {
            m_sizeKnown = false;
            QMetaObject::invokeMethod(&m_worker, [this] { askSize(); });
            while (!m_sizeKnown)
                m_changed.wait(&m_lock);
            m_sizeAge.start();
        }
        return m_size;
    }
    qint64 read(qint64 at, char *to, qint64 most) override
    {
        QMutexLocker l(&m_lock);
        for (int tries = 0; tries < 2;) {
            while (!m_blocks.empty() && at >= m_blocks.front().at + m_blocks.front().want)
                m_blocks.pop_front(); // the blocks follow on each other
            if (m_blocks.empty() || at < m_blocks.front().at) {
                begin(at);
                continue;
            }
            const Block &b = m_blocks.front();
            if (!b.done) {
                m_changed.wait(&m_lock);
                continue;
            }
            if (b.failed) {
                ++tries;
                m_blocks.clear();
                m_changed.wait(&m_lock, 300);
                continue;
            }
            const qint64 left = b.at + b.data.size() - at;
            if (left <= 0) { // the end, or it was when this was asked for
                const bool fresh = b.at == at;
                m_blocks.clear();
                if (fresh)
                    return 0;
                continue;
            }
            const qint64 n = qMin(most, left);
            memcpy(to, b.data.constData() + (at - b.at), n);
            if (m_blocks.size() < 3 && b.data.size() == b.want)
                add();
            return n;
        }
        return -1;
    }
    bool write(qint64, const char *, qint64) override { return false; }

private:
    void begin(qint64 at) // small at first, as a jump looks at several places
    {
        m_blocks.clear();
        QMetaObject::invokeMethod(&m_worker, [this] { abort(); });
        m_next = at;
        m_step = 256 << 10;
        add();
    }
    void add()
    {
        m_blocks.push_back({++m_serial, m_next, m_step, {}});
        QMetaObject::invokeMethod(&m_worker, [this, serial = m_serial, at = m_next, n = m_step] { ask(serial, at, n); });
        m_next += m_step;
        m_step = qMin<qint64>(m_step * 2, 4 << 20);
    }

    // On the thread
    QNetworkRequest request()
    {
        if (!m_net)
            m_net = new QNetworkAccessManager;
        QNetworkRequest q(m_url);
        q.setTransferTimeout(10s);
        q.setRawHeader("Authorization", "Bearer " + m_token);
        q.setRawHeader("Accept-Encoding", "identity");
        q.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        return q;
    }
    void abort()
    {
        const auto all = std::exchange(m_replies, {});
        for (QNetworkReply *r : all) {
            r->disconnect();
            r->abort();
            r->deleteLater();
        }
    }
    void askSize()
    {
        QNetworkReply *r = [this] { const auto q = request(); return m_net->head(q); }();
        QObject::connect(r, &QNetworkReply::finished, &m_worker, [this, r] {
            r->deleteLater();
            QMutexLocker l(&m_lock);
            m_size = r->error() ? -1 : r->header(QNetworkRequest::ContentLengthHeader).toLongLong();
            m_sizeKnown = true;
            m_changed.wakeAll();
        });
    }
    void ask(int serial, qint64 at, qint64 n)
    {
        QNetworkRequest q = request();
        q.setRawHeader("Range", "bytes=" + QByteArray::number(at) + '-' + QByteArray::number(at + n - 1));
        QNetworkReply *r = m_net->get(q);
        m_replies << r;
        QObject::connect(r, &QNetworkReply::finished, &m_worker, [this, r, serial] {
            r->deleteLater();
            m_replies.removeOne(r);
            const int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray data = r->readAll();
            QMutexLocker l(&m_lock);
            for (Block &b : m_blocks)
                if (b.serial == serial) {
                    b.done = true;
                    b.failed = status != 416 && (status != 206 || r->error());
                    b.data = b.failed || status == 416 ? QByteArray() : data;
                }
            m_changed.wakeAll();
        });
    }

    QUrl m_url;
    QByteArray m_token;
    QThread m_thread;
    QObject m_worker;
    QNetworkAccessManager *m_net = nullptr; // these two belong to the thread
    QList<QNetworkReply *> m_replies;
    QMutex m_lock; // for what follows
    QWaitCondition m_changed;
    std::list<Block> m_blocks;
    int m_serial = 0;
    qint64 m_next = 0, m_step = 0, m_size = -1;
    QElapsedTimer m_sizeAge;
    bool m_sizeKnown = false;
};
}

std::unique_ptr<StorageFile> openHttpFile(const QUrl &url, const QByteArray &token)
{
    auto f = std::make_unique<HttpFile>(url, token);
    return f->size() < 0 ? nullptr : std::move(f);
}
