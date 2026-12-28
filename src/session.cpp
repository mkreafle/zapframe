#include "session.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QSysInfo>

static QHash<QUrl, std::weak_ptr<Session>> s_open;
static QSet<int> s_slots; // folders in use; several devices may share a place, and several channels can be open

std::shared_ptr<Session> Session::open(const Stream &stream, const Place &place, qint64 memory)
{
    if (const auto known = s_open.value(stream.url).lock())
        return known;
    const std::shared_ptr<Session> s(new Session(stream, place, memory));
    s_open.insert(stream.url, s);
    s->restart();
    return s;
}

Session::Session(const Stream &stream, const Place &place, qint64 memory) : m_stream(stream)
{
    std::function<std::shared_ptr<Storage>()> storage;
    QString folder;
    if (!place.address.isEmpty()) {
        m_slot = 0;
        while (s_slots.contains(m_slot))
            ++m_slot;
        s_slots << m_slot;
        storage = [place] { return Storage::open(place.address, place.user, place.password); };
        folder = QStringLiteral(".zapframe-live-%1-%2").arg(QString::fromLatin1(QCryptographicHash::hash(QSysInfo::machineUniqueId(), QCryptographicHash::Sha256).toHex().left(8))).arg(m_slot);
    }
    m_tape = std::make_shared<Tape>(memory, storage, folder, place.most);
    m_retry.setSingleShot(true);
    m_retry.callOnTimeout(this, [this] { restart(); });
    connect(&m_feed, &Feed::lost, this, [this](int status) {
        m_status = status;
        if (m_tape->endTime() - m_began > 15000) // it did work for a while
            m_misses = 0;
        m_retry.start(qMin(500 << qMin(m_misses++, 6), 30000));
        emit lost();
    });
    connect(&m_feed, &Feed::unsuitable, this, [this] {
        m_unsuitable = true;
        emit refused();
    });
}

Session::~Session()
{
    m_feed.stop();
    m_tape->close();
    if (m_slot >= 0)
        s_slots.remove(m_slot);
    if (const auto it = s_open.find(m_stream.url); it != s_open.end() && it->expired())
        s_open.erase(it);
}

bool Session::flowing() const
{
    return !waiting() && QDateTime::currentMSecsSinceEpoch() - qMax(m_tape->endTime(), m_began) < 3000;
}

void Session::restart(bool missed)
{
    if (missed && !waiting()) // otherwise it is counted already
        ++m_misses;
    m_retry.stop();
    if (m_unsuitable)
        return;
    m_tape->cut();
    m_began = QDateTime::currentMSecsSinceEpoch();
    // After two plain tries, every other one uses the other container format.
    const bool other = m_misses >= 3 && m_misses % 2 && !m_stream.alternate.isEmpty();
    m_feed.start(m_tape, other ? m_stream.alternate : m_stream.url, m_stream.userAgent, m_stream.referrer);
    emit restarted();
}
