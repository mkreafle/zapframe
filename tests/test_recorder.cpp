#include "packets.h"
#include "hdhr.h"
#include "recorder.h"
#include "storage.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

// A channel that never ends, with numbered packets, and a picture.
class Station : public QTcpServer
{
public:
    int tuned = 0;
    Station()
    {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *s = nextPendingConnection();
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QTcpSocket::readyRead, s, [this, s] {
                const QByteArray path = s->readAll().split(' ').value(1);
                if (path == "/poster") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 6\r\nConnection: close\r\n\r\n\xff\xd8pict");
                    return s->disconnectFromHost();
                }
                if (path == "/film") {
                    s->write("HTTP/1.1 200 OK\r\nContent-Length: 9000000\r\n\r\n" + packet(0x100, 1) + packet(0x100, 2) + packet(0x100, 3));
                    return;
                }
                ++tuned;
                s->write("HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n");
                auto *t = new QTimer(s);
                t->callOnTimeout(s, [this, s] {
                    QByteArray b;
                    for (int i = 0; i < 50; ++i, ++m_n)
                        b += packet(0x100, m_n, m_n % 500 == 0);
                    s->write(b);
                });
                t->start(20);
            });
        });
    }
    QUrl url(const QString &path) const { return QStringLiteral("http://127.0.0.1:%1/%2").arg(serverPort()).arg(path); }

private:
    quint32 m_n = 0;
};

static qint64 now() { return QDateTime::currentSecsSinceEpoch(); }

class TestRecorder : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_count = 0;
    QString fresh() { const QString d = m_dir.filePath(QString::number(++m_count)); QDir().mkpath(d); return d; }

    static Recorder::Settings settings(const QString &d) { return {.address = d + "/library", .spare = d + "/spare", .before = 0, .after = 0, .patience = 500}; }
    static Recording show(const Station &s, int seconds, const QString &path = "a")
    {
        Recording r;
        r.source = "iptv"; r.channel = 5; r.name = "Five"; r.number = "5";
        r.stream.url = s.url(path);
        r.programme.start = now(); r.programme.stop = now() + seconds;
        r.programme.title = "A: Show?"; r.programme.subtitle = "Pilot"; r.programme.episode = "S1 E2"; r.programme.categories = {"Comedy"};
        r.programme.poster = s.url("poster").toString();
        return r;
    }
    // Whole packets, one after the other; the number of places where some are missing.
    static int gaps(const QString &file, qint64 *packets = nullptr)
    {
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly) || f.size() % 188 || !f.size())
            return -1;
        int out = 0;
        quint32 last = 0;
        for (qint64 i = 0; !f.atEnd(); ++i) {
            const QByteArray p = f.read(188);
            if (p[0] != 0x47)
                return -1;
            out += i && number(p) != last + 1;
            last = number(p);
        }
        if (packets)
            *packets = f.size() / 188;
        return out;
    }
    static QStringList files(const QString &d)
    {
        QStringList out;
        QDirIterator it(d, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (it.hasNext())
            out << QDir(d).relativeFilePath(it.next());
        out.sort();
        return out;
    }

private slots:
    void initTestCase() { QDir().mkpath(m_dir.path()); }

    void guideDetails()
    {
        const Guide g = Epg::parse(R"(<tv><programme start="20261227163000 +0000" stop="20261227183000 +0000" channel="1"><title>Film</title>
            <date>2023</date><category>Movie</category><category>Comedy</category><icon src="w" width="360" height="270"/><icon src="t" width="240" height="360"/>
            <episode-num system="dd_progid">MV01394030.0000</episode-num><rating system="MPAA"><value>PG</value></rating><star-rating><value>3/4</value></star-rating>
            <credits><director>D</director><actor role="X">A</actor><actor>B</actor></credits><new/><desc>Text</desc></programme>
            <programme start="20261227183000 +0000" stop="20261227190000 +0000" channel="1"><title>Show</title><image type="poster" size="3">p</image><icon src="i"/>
            <episode-num system="dd_progid">EP01.0002</episode-num><episode-num system="onscreen">S03E04</episode-num><desc>More</desc></programme></tv>)");
        const Programme a = g["1"][0], b = g["1"][1];
        QCOMPARE(a.image, "w"); QCOMPARE(a.poster, "t"); QCOMPARE(a.date, "2023"); QCOMPARE(a.rating, "PG");
        QCOMPARE(a.directors, QStringList{"D"}); QCOMPARE(a.actors, (QStringList{"A", "B"})); QCOMPARE(a.desc, "Text");
        QVERIFY(a.fresh); QVERIFY(Library::isFilm(a));
        QCOMPARE(b.poster, "p"); QCOMPARE(b.image, "i"); QCOMPARE(b.id, "EP01.0002"); QCOMPARE(b.episode, "S3 E4"); QCOMPARE(b.desc, "More");
        QVERIFY(!b.fresh); QVERIFY(!Library::isFilm(b));
        QCOMPARE(Library::path(a), "Movies/Film (2023)/Film (2023)");
        QCOMPARE(Library::path(b), "Shows/Show/Season 03/Show - S03E04");
        const Listing j = Hdhr::parseGuide(R"([{"GuideNumber":"5.1","Guide":[{"StartTime":1,"EndTime":2,"Title":"T","ImageURL":"i","OriginalAirdate":86400,"Filter":["Movies"]}]}])");
        QCOMPARE(j.guide["5.1"][0].image, "i"); QCOMPARE(j.guide["5.1"][0].date, "19700102"); QVERIFY(Library::isFilm(j.guide["5.1"][0]));
    }

    void names()
    {
        Programme p;
        p.start = QDateTime(QDate(2026, 12, 27), QTime(20, 0)).toSecsSinceEpoch(); p.stop = p.start + 5400;
        p.title = "News/Night"; 
        QVERIFY(Library::path(p).endsWith("/Season 2026/" + Storage::safeName(p.title) + " - 2026-12-27"));
        QVERIFY(!Library::path(p).section('/', 1).startsWith("News/"));
        QCOMPARE(Library::episodeKey(p), QString());
        p.directors = {"Somebody"}; // a guide that doesn't say that it is a film
        QVERIFY(Library::isFilm(p));
        p.categories = {"Series"};
        QVERIFY(!Library::isFilm(p));
        p.title = ".."; // must not lead out of the folder
        for (const QString &part : Library::path(p).split('/'))
            QVERIFY(part != ".." && !part.isEmpty());

        Recording r;
        r.programme = p; r.programme.title = "<A & B>"; r.programme.episode = "S2 E3"; r.name = "Five"; r.base = 7; r.state = Recording::Waiting;
        const Recording back = Recording::fromJson(r.toJson());
        QCOMPARE(back.programme.title, r.programme.title); QCOMPARE(back.base, 7); QCOMPARE(back.state, Recording::Waiting); QCOMPARE(back.programme.directors, p.directors);
        QXmlStreamReader x(Library::nfo(r));
        QHash<QString, QString> got;
        while (!x.atEnd())
            if (x.readNext() == QXmlStreamReader::StartElement && x.name() != u"episodedetails" && x.name() != u"actor")
                got.insert(x.name().toString(), x.readElementText());
        QVERIFY(!x.hasError());
        QCOMPARE(got["showtitle"], "<A & B>"); QCOMPARE(got["season"], "2"); QCOMPARE(got["episode"], "3"); QCOMPARE(got["director"], "Somebody");
    }

    void recording() // of what is being watched, with one connection, and with the part from before
    {
        Station s;
        const QString d = fresh();
        auto watching = Session::open({s.url("a"), {}, "Agent", {}}, {}, 64 << 20);
        const qint64 programmeStart = now();
        QTest::qWait(1500);
        Recorder rec(d + "/plan.json");
        rec.setSettings(settings(d));
        QSignalSpy done(&rec, &Recorder::finished);
        Recording r = show(s, 4);
        r.programme.start = programmeStart;
        const QString id = rec.add(r);
        QCOMPARE(rec.add(r), id); // only once
        QTRY_COMPARE(rec.find(id)->state, Recording::Running);
        watching.reset();
        QCOMPARE(rec.busyAt("iptv", now(), now() + 1), 1);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 9000);
        QCOMPARE(s.tuned, 1);
        const Recording *got = rec.find(id);
        QCOMPARE(got->state, Recording::Done);
        QVERIFY(got->problem.isEmpty());
        QCOMPARE(got->path, Library::path(r.programme));
        qint64 packets = 0;
        QCOMPARE(gaps(d + "/library/" + got->path + ".ts", &packets), 0);
        QVERIFY2(packets > 6000, qPrintable(QString::number(packets))); // 2500 a second, for 3 to 4 seconds
        QCOMPARE(got->size, packets * 188);
        const QString show = Library::showFolder(r.programme);
        QCOMPARE(files(d + "/library"), (QStringList{".zapper-recording/.ignore", ".zapper-recording/.plexignore", got->path + "-thumb.jpg", got->path + ".nfo", got->path + ".ts", show + "/poster.jpg", show + "/tvshow.nfo"}));
        QVERIFY(files(d + "/spare").isEmpty());
        // A second one of the same doesn't replace the first, and deleting it leaves the first alone.
        const QString again = rec.add([&] { Recording x = TestRecorder::show(s, 1); return x; }());
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 2, 6000);
        QCOMPARE(rec.find(again)->path, Library::path(r.programme) + " (2)");
        rec.remove(again, true);
        QTRY_COMPARE(files(d + "/library").size(), 7);
        rec.remove(id, true);
        QTRY_COMPARE(files(d + "/library").size(), 2);
        QTRY_VERIFY(!QDir(d + "/library/Shows/" + Storage::safeName("A: Show?")).exists());
        QVERIFY(rec.recordings().isEmpty());
    }

    void libraryGone() // it goes to this device, and to the library when that is back
    {
        Station s;
        const QString d = fresh();
        Recorder rec(d + "/plan.json");
        auto set = settings(d);
        QVERIFY(QFile(d + "/file").open(QIODevice::WriteOnly));
        set.address = d + "/file/library"; // can't be made
        rec.setSettings(set);
        QSignalSpy done(&rec, &Recorder::finished);
        const QString id = rec.add(show(s, 4));
        QTRY_VERIFY_WITH_TIMEOUT(rec.find(id)->problem.contains("kept on this device"), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(rec.find(id)->state, Recording::Waiting, 8000);
        QCOMPARE(done.size(), 0);
        QCOMPARE(files(d + "/spare").size(), 1);
        rec.setSettings(settings(d));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 4000);
        QCOMPARE(rec.find(id)->state, Recording::Done);
        qint64 packets = 0;
        QCOMPARE(gaps(d + "/library/" + rec.find(id)->path + ".ts", &packets), 0);
        QVERIFY(packets > 6000);
        QVERIFY(files(d + "/spare").isEmpty());
    }

    void restarted() // Zapper is closed and opened again in the middle
    {
        Station s;
        const QString d = fresh();
        QString id;
        {
            Recorder rec(d + "/plan.json");
            rec.setSettings(settings(d));
            id = rec.add(show(s, 6));
            QTest::qWait(2500);
            QCOMPARE(rec.find(id)->state, Recording::Running);
        }
        Recorder rec(d + "/plan.json");
        rec.setSettings(settings(d));
        QSignalSpy done(&rec, &Recorder::finished);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 9000);
        QCOMPARE(rec.find(id)->state, Recording::Done);
        QCOMPARE(gaps(d + "/library/" + rec.find(id)->path + ".ts"), 1); // the one interruption
        QCOMPARE(s.tuned, 2);
    }

    void unsuitable()
    {
        Station s;
        const QString d = fresh();
        Recorder rec(d + "/plan.json");
        rec.setSettings(settings(d));
        QSignalSpy done(&rec, &Recorder::finished);
        const QString id = rec.add(show(s, 30, "film"));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 4000);
        QCOMPARE(rec.find(id)->state, Recording::Failed);
        QVERIFY2(rec.find(id)->problem.contains("can't be recorded"), qPrintable(rec.find(id)->problem));
    }

    void breaks()
    {
        using B = AdBreaks::Breaks;
        QCOMPARE(AdBreaks::find({}, 3600), B{});
        QCOMPARE(AdBreaks::find({600.3, 630.2, 660.3, 675.3, 735.2, 1500}, 3600), (B{{600.3, 735.2}})); // 30, 30, 15 and 60 s
        QCOMPARE(AdBreaks::find({600, 612.6, 641, 1500}, 3600), B{}); // dark scenes
        QCOMPARE(AdBreaks::find({600, 630}, 3600), B{}); // one spot is no break
        QCOMPARE(AdBreaks::find({600, 630, 660, 668.3, 698.3, 728.3}, 3600), (B{{600, 728.3}})); // with something odd inside
        QCOMPARE(AdBreaks::find({20, 50, 80, 900}, 3600), (B{{0, 80}})); // the recording began in a break
        QCOMPARE(AdBreaks::find({1000, 1030, 1060, 2000, 2030, 2060}, 3600).size(), 2);
        AdBreaks::Result r;
        r.length = 100; r.rate = 29.97; r.breaks = {{10, 70.5}};
        QCOMPARE(AdBreaks::edl(r), "10.00\t70.50\t3\n");
        QVERIFY(AdBreaks::frames(r).startsWith("FILE PROCESSING COMPLETE   2997 FRAMES AT  2997\n-------------------\n299\t2112\n"));
        std::atomic_bool stop = false; // something that is no video
        QFile f(m_dir.filePath("no.ts"));
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(QByteArray(100000, 'x')));
        f.close();
        QVERIFY(!AdBreaks::scan(*Storage::open(m_dir.path(), {}, {})->open("no.ts", Storage::Read), stop).ok);
    }

    void scanning() // of a recording that is done, with files next to it
    {
        const QString d = fresh();
        QDir().mkpath(d + "/library/Movies/X");
        const QStringList spots{"30", "30", "30", "40"};
        QStringList args{"-v", "error"};
        QString graph;
        int n = 0;
        const auto add = [&](const QString &v, const QString &a) { args << "-f" << "lavfi" << "-i" << v << "-f" << "lavfi" << "-i" << a; graph += QStringLiteral("[%1:v][%2:a]").arg(n).arg(n + 1); n += 2; };
        for (const QString &t : spots) {
            add("testsrc2=s=160x120:r=25:d=" + t, "sine=r=48000:d=" + t);
            add("color=black:s=160x120:r=25:d=0.4", "anullsrc=r=48000:cl=mono:d=0.4");
        }
        args << "-filter_complex" << graph + QStringLiteral("concat=n=%1:v=1:a=1[v][a]").arg(n / 2) << "-map" << "[v]" << "-map" << "[a]" << "-c:v" << "mpeg2video" << "-c:a" << "mp2" << "-f" << "mpegts" << d + "/library/Movies/X/X.ts";
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", args);
        if (!ffmpeg.waitForStarted())
            QSKIP("needs ffmpeg");
        QVERIFY(ffmpeg.waitForFinished(20000) && !ffmpeg.exitCode());
        Recording r;
        r.id = "x"; r.state = Recording::Done; r.path = "Movies/X/X"; r.programme.title = "X";
        QFile f(d + "/plan.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{"recordings", QJsonArray{r.toJson()}}}).toJson());
        f.close();
        Recorder rec(d + "/plan.json");
        rec.setSettings(settings(d));
        QTRY_VERIFY_WITH_TIMEOUT(rec.find("x")->scanned, 15000);
        QCOMPARE(rec.find("x")->breaks.size(), 1);
        QVERIFY(qAbs(rec.find("x")->breaks[0].second - 91.2) < 0.5); // three times 30.4
        QCOMPARE(files(d + "/library"), (QStringList{"Movies/X/X.edl", "Movies/X/X.ts", "Movies/X/X.txt"}));
        QVERIFY(Recording::fromJson(rec.find("x")->toJson()).scanned);
    }

    void series()
    {
        const QString d = fresh();
        Recorder rec(d + "/plan.json"); // no settings, so nothing starts
        const auto episode = [](int e, qint64 from, bool fresh = false) {
            Programme p;
            p.title = "Show"; p.episode = QStringLiteral("S1 E%1").arg(e); p.start = now() + from; p.stop = p.start + 1800; p.fresh = fresh;
            return p;
        };
        QHash<int, QList<Programme>> guide{{1, {episode(1, 3600), episode(2, 7200, true), episode(1, 90000)}}, {2, {episode(2, 7200), episode(3, 9000)}}};
        guide[1][1].title = "show";
        const QList<Channel> channels = [] { Channel a, b; a.id = 1; a.number = "1"; b.id = 2; b.number = "2"; return QList<Channel>{a, b}; }();
        const auto plan = [&] { rec.plan("iptv", channels, [&](int c) { return guide.value(c); }, [](int c) { return Session::Stream{QUrl(QStringLiteral("http://x/%1").arg(c))}; }); };
        rec.addSeries({{}, "Show", "iptv", 0, false});
        plan();
        plan();
        QCOMPARE(rec.recordings().size(), 3); // each episode once
        QCOMPARE(rec.busyAt("iptv", now(), now() + 86400), 2); // the second runs into the third, elsewhere
        // The programme moves, and the recording with it.
        const QString first = rec.recordings()[0].id;
        guide[1][0].start += 600; guide[1][0].stop += 600;
        plan();
        QCOMPARE(rec.find(first)->programme.start, guide[1][0].start);
        QCOMPARE(rec.recordings().size(), 3);
        rec.stop(first); // not wanted, also not at the later showing
        plan();
        QCOMPARE(rec.recordings().size(), 2);
        rec.removeSeries(rec.series()[0].id);
        QCOMPARE(rec.recordings().size(), 0);
        rec.addSeries({{}, "Show", "iptv", 1, true});
        guide[1][1].episode = "S1 E9";
        plan();
        QCOMPARE(rec.recordings().size(), 1);
        QCOMPARE(rec.recordings()[0].programme.episode, "S1 E9");
    }

    void missed()
    {
        const QString d = fresh();
        Recorder rec(d + "/plan.json");
        Station s;
        Recording r = show(s, -5);
        const QString id = rec.add(r);
        rec.setSettings(settings(d));
        QTRY_COMPARE(rec.find(id)->state, Recording::Failed);
        QCOMPARE(QFile(d + "/plan.json").permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    }
};
QTEST_GUILESS_MAIN(TestRecorder)
#include "test_recorder.moc"
