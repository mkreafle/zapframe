#include "tape.h"
#include <QDeadlineTimer>
#include <limits>
#include <algorithm>
#include <cstring>

Tape::Tape(qint64 memory, std::function<std::shared_ptr<Storage>()> open, const QString &folder, qint64 most)
    : m_memory(memory), m_most(most), m_open(std::move(open)), m_folder(folder)
{
    if (m_open && m_most > 0)
        m_writer = std::thread(&Tape::writer, this);
}

Tape::~Tape()
{
    {
        QMutexLocker l(&m_lock);
        m_quit = m_closed = true;
        m_more.wakeAll();
        m_work.wakeAll();
    }
    {
        QMutexLocker l(&m_readLock);
        m_readFile.reset(); // or it couldn't be deleted everywhere
        m_reader.reset();
    }
    if (m_writer.joinable())
        m_writer.join();
}

QString Tape::name(int file) { return QStringLiteral("live-%1.ts").arg(file, 6, 10, QLatin1Char('0')); }

void Tape::append(const char *data, qint64 size, qint64 now)
{
    QMutexLocker l(&m_lock);
    if (m_closed)
        return;
    m_rest.append(data, size);
    const char *p = m_rest.constData();
    const qint64 n = m_rest.size();
    qint64 i = 0, good = 0;
    QByteArray fresh;
    fresh.reserve(n);
    while (n - i >= kPacket) {
        // Bytes that don't belong to a packet are dropped, so that every offset is the start of one.
        if (p[i] != 0x47 || (n - i > kPacket && p[i + kPacket] != 0x47)) {
            ++i;
            continue;
        }
        packet(p + i, m_end + good, now);
        fresh.append(p + i, kPacket);
        good += kPacket;
        i += kPacket;
    }
    m_rest.remove(0, i);
    if (fresh.isEmpty())
        return;
    if (m_marks.empty() || now - m_marks.back().time >= 500)
        m_marks.push_back({m_end, now, false});
    m_lastTime = now;
    if (m_pieces.empty() || m_pieces.back().size >= kPiece) {
        m_pieces.push_back({m_end, {}, 0, false, m_open && m_most > 0 ? m_nextFile++ : -1});
        m_pieces.back().data.reserve(kPiece + 65536);
        m_work.wakeAll(); // the one before it is complete
    }
    m_pieces.back().data += fresh;
    m_pieces.back().size += fresh.size();
    m_end += fresh.size();
    trim();
    m_more.wakeAll();
}

// Finds the tables and the key frames. Streams that don't mark key frames only get the half-second marks.
void Tape::packet(const char *data, qint64 at, qint64 now)
{
    const auto *p = reinterpret_cast<const uchar *>(data);
    const int pid = (p[1] & 0x1f) << 8 | p[2];
    const bool starts = p[1] & 0x40;
    const int adaptation = p[3] & 0x20 ? 1 + p[4] : 0;
    if (starts && (pid == 0 || pid == m_pmtPid) && p[3] & 0x10 && 4 + adaptation < kPacket) {
        const uchar *s = p + 4 + adaptation, *stop = p + kPacket;
        s += 1 + *s;
        if (pid == 0) {
            for (const uchar *e = s + 8; e + 4 <= stop && e + 4 <= s + 3 + ((s[1] & 15) << 8 | s[2]) - 4; e += 4)
                if (e[0] | e[1]) { // programme 0 is something else
                    m_pmtPid = (e[2] & 0x1f) << 8 | e[3];
                    break;
                }
            m_pat = QByteArray(data, kPacket);
        } else if (s + 3 <= stop && s + 3 + ((s[1] & 15) << 8 | s[2]) <= stop) { // only tables that fit in one packet
            m_pmt = QByteArray(data, kPacket);
        } else {
            m_pmt.clear();
        }
        if (const QByteArray t = m_pat.isEmpty() || m_pmt.isEmpty() ? QByteArray() : m_pat + m_pmt; !t.isEmpty()) {
            // The counters in them go up all the time, and changes in those don't matter.
            const auto same = [](QByteArray a, QByteArray b) {
                if (a.size() != b.size())
                    return false;
                for (QByteArray *x : {&a, &b})
                    (*x)[3] = (*x)[kPacket + 3] = 0;
                return a == b;
            };
            if (m_tables.empty() || !same(m_tables.rbegin()->second, t))
                m_tables[at] = t;
        }
    }
    if (starts && p[3] & 0x10 && 4 + adaptation + 4 < kPacket) {
        const uchar *pes = p + 4 + adaptation, *stop = p + kPacket;
        const bool video = !pes[0] && !pes[1] && pes[2] == 1 && (pes[3] & 0xf0) == 0xe0; // sound may be marked as well
        bool key = video && adaptation > 1 && p[5] & 0x40;
        // Not everybody marks them. The description of the picture in front of one is enough: H.264's, or MPEG-2's.
        for (const uchar *b = pes + 9; video && !key && b + 4 <= stop; ++b) {
            if (b[0] || b[1] || b[2] != 1)
                continue;
            key = b[3] == 0xb3 || (b[3] < 0x80 && b[3] & 0x60 && (b[3] & 31) == 7);
            if (!b[3] || (b[3] < 0x80 && ((b[3] & 31) == 1 || (b[3] & 31) == 5)))
                break; // the picture itself
        }
        if (key)
            m_marks.push_back({at, now, true});
    }
}

void Tape::cut()
{
    QMutexLocker l(&m_lock);
    m_rest.clear();
    m_pat.clear();
    m_pmt.clear();
    m_pmtPid = -1;
    if (m_end && (m_cuts.empty() || m_cuts.back() != m_end))
        m_cuts.push_back(m_end);
    m_more.wakeAll();
}

void Tape::close()
{
    QMutexLocker l(&m_lock);
    m_closed = true;
    m_more.wakeAll();
    m_work.wakeAll();
}

void Tape::wake()
{
    QMutexLocker l(&m_lock);
    m_more.wakeAll();
}

void Tape::trim()
{
    // Memory: parts that are on the storage leave it, except the newest. Those that aren't go only when it is full.
    qint64 held = 0;
    for (const Piece &p : m_pieces)
        held += p.data.size();
    for (Piece &p : m_pieces) {
        if (held <= qMin(kFresh, m_memory))
            break;
        if (p.stored && !p.data.isEmpty()) {
            held -= p.data.size();
            p.data = {};
        }
    }
    qint64 total = 0;
    for (const Piece &p : m_pieces)
        total += p.size;
    const auto dropFirst = [&] {
        const Piece &p = m_pieces.front();
        held -= p.data.size();
        total -= p.size;
        if (p.stored)
            m_unused << name(p.file);
        m_pieces.pop_front();
    };
    // What isn't written can't be left out from the middle, so the oldest parts go along with it.
    while (m_pieces.size() > 2 && (held > m_memory || (m_most > 0 && total > m_most)))
        dropFirst();
    const qint64 first = m_pieces.front().at;
    while (m_marks.size() > 1 && m_marks[1].at <= first)
        m_marks.pop_front();
    while (!m_cuts.empty() && m_cuts.front() <= first)
        m_cuts.pop_front();
    while (m_tables.size() > 1 && std::next(m_tables.begin())->first <= first)
        m_tables.erase(m_tables.begin());
    if (!m_unused.isEmpty())
        m_work.wakeAll();
}

void Tape::writer()
{
    std::shared_ptr<Storage> storage;
    bool prepared = false;
    QStringList leftovers;
    QMutexLocker l(&m_lock);
    for (;;) {
        QByteArray data;
        int file = -1;
        // The last piece is still growing.
        for (size_t i = 0; !m_quit && i + 1 < m_pieces.size(); ++i)
            if (!m_pieces[i].stored) {
                data = m_pieces[i].data;
                file = m_pieces[i].file;
                break;
            }
        QStringList unused = std::exchange(m_unused, {});
        const bool last = m_quit;
        if (last)
            for (const Piece &p : m_pieces)
                if (p.stored)
                    unused << name(p.file);
        if (file < 0 && unused.isEmpty()) {
            if (last)
                return;
            m_work.wait(&m_lock);
            continue;
        }
        l.unlock();
        bool ok = false;
        if (!storage)
            storage = m_open();
        if (storage && !prepared) {
            prepared = storage->makePath(m_folder);
            for (const QString &f : storage->list(m_folder)) // left over from a run that didn't end well
                if (f.startsWith(u"live-") && f.endsWith(u".ts"))
                    storage->remove(m_folder + u'/' + f);
        }
        if (storage && file >= 0)
            ok = storage->writeAll(m_folder + u'/' + name(file), data);
        if (storage)
            for (const QString &f : std::as_const(unused))
                storage->remove(m_folder + u'/' + f);
        if (!ok && file >= 0)
            storage.reset(); // look for it again
        if (last && storage)
            storage->remove(m_folder); // only if it is empty
        if (last)
            storage.reset();
        l.relock();
        if (last)
            return;
        if (file < 0)
            continue;
        const auto it = std::find_if(m_pieces.begin(), m_pieces.end(), [&](const Piece &p) { return p.file == file; });
        if (it == m_pieces.end()) {
            if (ok)
                m_unused << name(file); // dropped while it was being written
        } else {
            it->stored = ok;
            m_stored = ok;
        }
        if (!ok && !m_quit)
            m_work.wait(&m_lock, 5000);
    }
}

qint64 Tape::begin() const { QMutexLocker l(&m_lock); return m_pieces.empty() ? 0 : m_pieces.front().at; }
qint64 Tape::end() const { QMutexLocker l(&m_lock); return m_end; }
qint64 Tape::beginTime() const { QMutexLocker l(&m_lock); return m_marks.empty() ? 0 : m_marks.front().time; }
qint64 Tape::endTime() const { QMutexLocker l(&m_lock); return m_lastTime; }
bool Tape::onStorage() const { QMutexLocker l(&m_lock); return m_stored; }

qint64 Tape::timeAt(qint64 offset) const
{
    QMutexLocker l(&m_lock);
    const auto it = std::upper_bound(m_marks.begin(), m_marks.end(), offset, [](qint64 o, const Mark &m) { return o < m.at; });
    return it == m_marks.begin() ? (m_marks.empty() ? 0 : m_marks.front().time) : std::prev(it)->time;
}

qint64 Tape::startAt(qint64 time) const
{
    QMutexLocker l(&m_lock);
    if (m_marks.empty())
        return m_end;
    const qint64 first = m_pieces.front().at;
    auto it = std::upper_bound(m_marks.begin(), m_marks.end(), time, [](qint64 t, const Mark &m) { return t < m.time; });
    const auto plain = it == m_marks.begin() ? it : std::prev(it);
    // The last key frame at or before the time, if there is one not too long before it.
    for (auto k = it; k != m_marks.begin();) {
        --k;
        if (plain->time - k->time > 12000 || k->at < first)
            break;
        if (k->key)
            return k->at;
    }
    for (; it != m_marks.end() && it->time - time < 5000; ++it) // at the very beginning, the next one
        if (it->key && it->at >= first)
            return it->at;
    return qMax(first, plain->at);
}

qint64 Tape::nextKey(qint64 offset, int wait, const std::atomic_bool &stop) const
{
    QMutexLocker l(&m_lock);
    const QDeadlineTimer until(wait);
    for (;;) {
        const auto cut = std::upper_bound(m_cuts.begin(), m_cuts.end(), offset);
        const qint64 end = cut == m_cuts.end() ? std::numeric_limits<qint64>::max() : *cut;
        for (auto m = std::lower_bound(m_marks.begin(), m_marks.end(), offset, [](const Mark &x, qint64 o) { return x.at < o; }); m != m_marks.end() && m->at < end; ++m)
            if (m->key)
                return m->at;
        if (m_closed || stop || until.hasExpired() || end != std::numeric_limits<qint64>::max())
            return -1;
        m_more.wait(&m_lock, 100);
    }
}

qint64 Tape::lastCut() const
{
    QMutexLocker l(&m_lock);
    return m_cuts.empty() ? 0 : m_cuts.back();
}

qint64 Tape::cutAfter(qint64 offset) const
{
    QMutexLocker l(&m_lock);
    const auto it = std::upper_bound(m_cuts.begin(), m_cuts.end(), offset);
    return it == m_cuts.end() ? -1 : *it;
}

QByteArray Tape::tables(qint64 offset) const
{
    QMutexLocker l(&m_lock);
    auto it = m_tables.upper_bound(offset);
    if (it == m_tables.begin())
        return {};
    --it;
    for (const qint64 c : m_cuts) // those from before an interruption may be wrong
        if (it->first < c && c <= offset)
            return {};
    return it->second;
}

qint64 Tape::read(qint64 offset, char *to, qint64 most, qint64 start, const std::atomic_bool &stop)
{
    int file;
    qint64 inside, n, until = -1;
    {
        QMutexLocker l(&m_lock);
        for (;;) {
            if (stop)
                return 0;
            const auto cut = std::upper_bound(m_cuts.begin(), m_cuts.end(), start);
            until = cut == m_cuts.end() ? -1 : *cut;
            if (until >= 0 && offset >= until)
                return 0;
            if (offset < m_end)
                break;
            if (m_closed)
                return 0;
            m_more.wait(&m_lock);
        }
        if (offset < m_pieces.front().at)
            return -1;
        const auto it = std::prev(std::upper_bound(m_pieces.begin(), m_pieces.end(), offset, [](qint64 o, const Piece &p) { return o < p.at; }));
        inside = offset - it->at;
        n = qMin(most, it->size - inside);
        if (until >= 0)
            n = qMin(n, until - offset);
        if (!it->data.isEmpty()) {
            memcpy(to, it->data.constData() + inside, n);
            return n;
        }
        file = it->file;
    }
    QMutexLocker r(&m_readLock);
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!m_reader)
            m_reader = m_open();
        if (!m_reader)
            return -1;
        if (m_readNumber != file || !m_readFile) {
            m_readFile = m_reader->open(m_folder + u'/' + name(file), Storage::Read);
            m_readNumber = file;
        }
        if (const qint64 got = m_readFile ? m_readFile->read(inside, to, n) : -1; got > 0)
            return got;
        m_readFile.reset();
        m_reader.reset();
    }
    return -1;
}
