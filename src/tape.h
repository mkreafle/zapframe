#pragma once
#include "storage.h"
#include <QByteArray>
#include <QMutex>
#include <QWaitCondition>
#include <atomic>
#include <deque>
#include <functional>
#include <map>
#include <thread>

// The last stretch of a live MPEG transport stream, written at one end and read anywhere. New data stays in
// memory; with a storage it is also written there, and memory then only holds what isn't written yet and the
// newest part. When the storage is slow or gone the tape gets shorter, but watching live never waits for it.
class Tape
{
public:
    static constexpr int kPacket = 188;
    static constexpr qint64 kPiece = 4 << 20;
    static constexpr qint64 kFresh = 24 << 20; // the newest part is always in memory

    // memory: most bytes to keep there. most: the same for the storage, 0 without one.
    explicit Tape(qint64 memory, std::function<std::shared_ptr<Storage>()> open = {}, const QString &folder = {}, qint64 most = 0);
    ~Tape();

    void append(const char *data, qint64 size, qint64 now); // any amount; now in ms
    void cut(); // the stream was interrupted: what follows is a new recording for the player
    void close(); // no more will come; readers get the rest

    qint64 begin() const; // offsets into the whole stream since the start
    qint64 end() const;
    qint64 beginTime() const; // ms, as given to append
    qint64 endTime() const;
    qint64 timeAt(qint64 offset) const;
    qint64 startAt(qint64 time) const; // where to start reading for that time: a key frame if they are marked
    // The first key frame from there on. Waits up to so many ms for one, or until stop becomes true; -1 if there is none
    // before the next interruption.
    qint64 nextKey(qint64 offset, int wait, const std::atomic_bool &stop) const;
    qint64 cutAfter(qint64 offset) const; // the next interruption, or -1
    qint64 lastCut() const; // where the current connection began
    bool onStorage() const; // false while everything is in memory
    // The programme tables that a player needs before it understands anything after this offset.
    QByteArray tables(qint64 offset) const;

    // Bytes read; 0 at the end or at the first cut after start; -1 if this part is no longer there. Waits for new
    // data unless stop becomes true (call wake after setting it).
    qint64 read(qint64 offset, char *to, qint64 most, qint64 start, const std::atomic_bool &stop);
    void wake();

private:
    struct Piece {
        qint64 at = 0;
        QByteArray data; // empty once it is only on the storage
        qint64 size = 0;
        bool stored = false;
        int file = -1; // number of its file on the storage
    };
    struct Mark { qint64 at, time; bool key; };
    void packet(const char *p, qint64 at, qint64 now);
    void trim(); // with the lock held
    void writer();
    static QString name(int file);

    mutable QMutex m_lock;
    mutable QWaitCondition m_more;
    QWaitCondition m_work;
    std::deque<Piece> m_pieces;
    std::deque<Mark> m_marks;
    std::deque<qint64> m_cuts;
    std::map<qint64, QByteArray> m_tables; // from which offset
    QByteArray m_rest, m_pat, m_pmt; // an unfinished packet, and the last tables seen
    int m_pmtPid = -1;
    qint64 m_end = 0, m_memory, m_most, m_lastTime = 0;
    bool m_closed = false, m_quit = false, m_stored = false;
    int m_nextFile = 0;
    QStringList m_unused; // files to delete
    std::function<std::shared_ptr<Storage>()> m_open;
    QString m_folder;
    std::thread m_writer;
    // Reading goes through a connection of its own, so that it doesn't wait for the writer.
    QMutex m_readLock;
    std::shared_ptr<Storage> m_reader;
    std::unique_ptr<StorageFile> m_readFile;
    int m_readNumber = -1;
};
