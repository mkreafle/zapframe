#pragma once
#include "storage.h"
#include <QList>
#include <QPair>
#include <atomic>

// Finds the commercial breaks in a recording, for programs that can skip or cut them. There are two signs: the
// channel's logo is gone, and between spots of a multiple of five seconds there is a black and silent moment.
// It can be wrong, so the recording itself is never changed.
namespace AdBreaks {
using Breaks = QList<QPair<double, double>>; // seconds from the start
struct Result {
    bool ok = false; // could be read
    double length = 0, rate = 0; // seconds, pictures per second
    QList<double> gaps; // black and silent moments
    Breaks bare; // without the logo; empty if there is none to be sure of
    bool logo = false;
    Breaks breaks;
};
Breaks find(const QList<double> &gaps, double length); // from the gaps alone
// How much of the logo is seen, once per so many seconds: the parts without it, from gap to gap where there are any.
Breaks withoutLogo(const QList<float> &seen, double every, const QList<double> &gaps, double length);
Breaks combine(const Breaks &bare, const Breaks &spots);
Result scan(StorageFile &file, const std::atomic_bool &stop); // takes minutes; for a thread of low priority
QByteArray edl(const Result &r); // for Kodi, MPlayer and others: start, end, 3 for a commercial break
QByteArray frames(const Result &r); // the text that Comskip writes
}
