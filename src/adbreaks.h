#pragma once
#include "storage.h"
#include <QList>
#include <QPair>
#include <atomic>

// Finds the commercial breaks in a recording, for programs that can skip or cut them. Between two spots there
// are some black pictures without sound, and spots last a multiple of five seconds. It can be wrong, so the
// recording itself is never changed.
namespace AdBreaks {
using Breaks = QList<QPair<double, double>>; // seconds from the start
struct Result {
    bool ok = false; // could be read
    double length = 0, rate = 0; // seconds, pictures per second
    QList<double> gaps; // black and silent moments
    Breaks breaks;
};
Breaks find(const QList<double> &gaps, double length); // from the gaps alone
Result scan(StorageFile &file, const std::atomic_bool &stop); // takes minutes; for a thread of low priority
QByteArray edl(const Result &r); // for Kodi, MPlayer and others: start, end, 3 for a commercial break
QByteArray frames(const Result &r); // the text that Comskip writes
}
