// Tries the conversion on a file: convert FILE FOLDER
#include "convert.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <cstdio>
int main(int, char **argv)
{
    const QFileInfo i(QString::fromLocal8Bit(argv[1]));
    const auto from = Storage::open(i.absolutePath(), {}, {})->open(i.fileName(), Storage::Read);
    const auto to = Storage::open(QString::fromLocal8Bit(argv[2]), {}, {});
    const std::atomic_bool stop = false;
    QElapsedTimer t;
    t.start();
    const auto r = Convert::run(*from, [&](const QString &kind) { return std::shared_ptr<StorageFile>(to->open(i.completeBaseName() + '.' + kind, Storage::Write)); }, stop);
    const auto made = r.state == Convert::Result::Done ? to->open(i.completeBaseName() + '.' + r.extension, Storage::Read) : nullptr;
    printf("%s: %s %s, %lld pictures, %.1f s, whole %d, took %.1f s\n", qPrintable(i.fileName()), (const char *[]){"done", "unfit", "failed", "stopped"}[r.state], qPrintable(r.extension),
           (long long)r.pictures, r.length, made && Convert::check(*made, r), t.elapsed() / 1000.0);
}
