#pragma once
#include "storage.h"
#include <atomic>
#include <functional>

// Puts a recording into another kind of file. Picture and sound stay exactly the same, so it is quick.
namespace Convert {
struct Result {
    enum State { Done, Unfit, Failed, Stopped } state = Failed; // Unfit: there is nothing that could be converted
    QString extension; // mp4, or mkv for what players don't expect in an mp4
    qint64 pictures = 0;
    double length = 0; // seconds
};
// open gets the extension. The times stay those that AdBreaks::scan finds.
Result run(StorageFile &from, const std::function<std::shared_ptr<StorageFile>(const QString &extension)> &open, const std::atomic_bool &stop);
bool check(StorageFile &file, const Result &expected); // whether all of it arrived
}
