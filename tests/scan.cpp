// Tries the commercial detector on a file: scan FILE
#include "adbreaks.h"
#include <QElapsedTimer>
#include <QFileInfo>
#include <cstdio>
int main(int, char **argv)
{
    const QFileInfo i(QString::fromLocal8Bit(argv[1]));
    const auto s = Storage::open(i.absolutePath(), {}, {});
    const auto f = s->open(i.fileName(), Storage::Read);
    std::atomic_bool stop = false;
    QElapsedTimer t;
    t.start();
    const auto r = AdBreaks::scan(*f, stop);
    printf("ok %d, %.1f s at %.2f, took %.1f s\ngaps:", r.ok, r.length, r.rate, t.elapsed() / 1000.0);
    double last = 0;
    for (const double g : r.gaps) { printf(" %.1f(+%.1f)", g, g - last); last = g; }
    printf("\nlogo %d:", r.logo);
    for (const auto &[a, b] : r.bare) printf(" %.0f-%.0f", a, b);
    printf("\n%s%s", AdBreaks::edl(r).constData(), AdBreaks::frames(r).constData());
}
