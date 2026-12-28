#include "feed.h"
#include "packets.h"
#include "tape.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>
#include <chrono>

class TestTape : public QObject
{
    Q_OBJECT
    // A megabyte is about 5578 packets; time goes on by 10 ms for every 100 packets.
    static void fill(Tape &t, int packets, quint32 &n)
    {
        for (int i = 0; i < packets; i += 100) {
            QByteArray b;
            for (int j = 0; j < 100; ++j, ++n)
                b += packet(0x100, n, n % 5000 == 0);
            t.append(b.constData(), b.size(), 1000 + n / 10);
        }
    }
    static quint32 at(Tape &t, qint64 offset)
    {
        std::atomic_bool stop = false;
        QByteArray p(188, 0);
        const qint64 n = t.read(offset, p.data(), 188, offset, stop);
        return n == 188 ? number(p) : 0xffffffff;
    }

private slots:
    void alignment()
    {
        Tape t(64 << 20);
        QByteArray b = "junk";
        for (int i = 0; i < 10; ++i)
            b += packet(0x100, i);
        for (const char c : b) // in the smallest pieces
            t.append(&c, 1, 5);
        QCOMPARE(t.end(), 1880);
        QCOMPARE(at(t, 0), 0u);
        QCOMPARE(at(t, 9 * 188), 9u);
    }
    void memoryOnly()
    {
        Tape t(20 << 20);
        quint32 n = 0;
        fill(t, 200000, n); // 36 MB
        QVERIFY(t.begin() > 0);
        QVERIFY(t.end() - t.begin() <= (20 << 20) + Tape::kPiece);
        QVERIFY(t.end() - t.begin() > (14 << 20));
        QCOMPARE(at(t, t.begin()), quint32(t.begin() / 188));
        QCOMPARE(at(t, 0), 0xffffffff);
        QCOMPARE(t.endTime(), 1000 + 199900 / 10 + 10);
        // Starts at a marked key frame at or before the time
        const qint64 s = t.startAt(t.endTime() - 3000);
        QCOMPARE(at(t, s) % 5000, 0u);
        QVERIFY(t.timeAt(s) <= t.endTime() - 3000 && t.timeAt(s) > t.endTime() - 4000);
        QVERIFY(t.startAt(0) >= t.begin());
        QVERIFY(t.timeAt(t.begin()) >= 1000);
    }
    void keyFrames()
    {
        Tape t(20 << 20);
        const std::atomic_bool go = false, stop = true;
        QCOMPARE(t.nextKey(0, 0, go), -1);
        const auto add = [&](const QByteArray &p) { t.append(p.constData(), p.size(), 1000); };
        const auto picture = [](char kind) { // without the mark
            QByteArray p = packet(0x100, 1);
            p[1] = char(p[1] | 0x40);
            p.replace(4, 15, QByteArray::fromHex("000001e000008000000000000109f0")); // and an access unit delimiter
            p.replace(20, 3, QByteArray::fromHex("000001"));
            p[23] = kind;
            return p;
        };
        for (int i = 0; i < 5; ++i)
            add(packet(0x100, i));
        add(picture(char(0x41))); // a picture that needs others
        QCOMPARE(t.nextKey(0, 0, go), -1);
        add(picture(char(0x67)));
        QCOMPARE(t.nextKey(0, 0, go), 6 * 188);
        QCOMPARE(t.nextKey(7 * 188, 60000, stop), -1);
        add(picture(char(0xb3)));
        add(packet(0x100, 8, true));
        QCOMPARE(t.nextKey(6 * 188 + 1, 0, go), 7 * 188);
        QCOMPARE(t.nextKey(8 * 188, 0, go), 8 * 188);
        t.cut();
        add(packet(0x100, 9, true));
        QCOMPARE(t.nextKey(8 * 188 + 1, 60000, go), -1); // not beyond an interruption
        QCOMPARE(t.nextKey(9 * 188, 0, go), 9 * 188);
    }

    void cuts()
    {
        Tape t(64 << 20);
        quint32 n = 0;
        fill(t, 1000, n);
        const qint64 c = t.end();
        t.cut();
        t.cut();
        fill(t, 1000, n);
        QCOMPARE(t.cutAfter(0), c);
        QCOMPARE(t.cutAfter(c), -1);
        std::atomic_bool stop = false;
        QByteArray b(4096, 0);
        QCOMPARE(t.read(c - 188, b.data(), 4096, 0, stop), 188);
        QCOMPARE(t.read(c, b.data(), 4096, 0, stop), 0);
        QCOMPARE(t.read(c, b.data(), 4096, c, stop), 4096);
    }
    void cutWhileWaiting()
    {
        Tape t(64 << 20);
        quint32 n = 0;
        fill(t, 100, n);
        const qint64 c = t.end();
        std::atomic_bool stop = false;
        qint64 got = -5;
        std::thread r([&] { char b[188]; got = t.read(c, b, 188, 0, stop); });
        QTest::qWait(50);
        t.cut();
        fill(t, 100, n);
        r.join();
        QCOMPARE(got, 0);
        std::thread s([&] { char b[188]; got = t.read(t.end(), b, 188, c, stop); });
        QTest::qWait(50);
        stop = true;
        t.wake();
        s.join();
        QCOMPARE(got, 0);
    }
    void programmeTables()
    {
        Tape t(64 << 20);
        const QByteArray pat = packet(0, 1, false, QByteArray::fromHex("00b00d0001c100000001f000") + QByteArray(4, 0));
        const QByteArray pmt = packet(0x1000, 2, false, QByteArray::fromHex("02b0120001c10000e100f0001be100f000") + QByteArray(4, 0));
        t.append(pat.constData(), 188, 1);
        QCOMPARE(t.tables(0), QByteArray());
        t.append(pmt.constData(), 188, 2);
        quint32 n = 0;
        fill(t, 100, n);
        QCOMPARE(t.tables(t.end()), pat + pmt);
        QByteArray later = pat; later[3] = 0x15; // only the counter is different
        t.append(later.constData(), 188, 3);
        QCOMPARE(t.tables(t.end()), pat + pmt);
        t.cut();
        fill(t, 100, n);
        QCOMPARE(t.tables(t.end()), QByteArray());
    }
    void names()
    {
        QCOMPARE(Storage::networkAddress("\\\\nas\\tv\\zapframe\\"), "smb://nas/tv/zapframe");
        QCOMPARE(Storage::networkAddress(" SMB://1.2.3.4/a b"), "smb://1.2.3.4/a b");
        QCOMPARE(Storage::networkAddress("//nas/tv"), "smb://nas/tv");
        for (const char *bad : {"", "nas/tv", "smb://nas", "http://nas/tv"})
            QCOMPARE(Storage::networkAddress(bad), QString());
        QCOMPARE(Storage::safeName("What? A/B: \"C\"..."), "What A B- C");
        QCOMPARE(Storage::safeName("../.."), "Untitled");
        QCOMPARE(Storage::safeName("???"), "Untitled");
    }
    // The same on this device and on the shares listed in the file ZAPFRAME_TEST_SHARES, one per line: address|user|password
    void onStorage_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<QString>("user");
        QTest::addColumn<QString>("password");
        QTest::newRow("here") << m_dir.path() + "/a b" << "" << "";
        QFile shares(qEnvironmentVariable("ZAPFRAME_TEST_SHARES"));
        const QByteArray list = shares.open(QIODevice::ReadOnly) ? shares.readAll().trimmed() : QByteArray();
        for (const QByteArray &s : list.split('\n'))
            if (const auto p = s.split('|'); p.size() == 3)
                QTest::newRow(p[0].constData()) << QString::fromUtf8(p[0]) + "/test" << QString::fromUtf8(p[1]) << QString::fromUtf8(p[2]);
    }
    void onStorage()
    {
        QFETCH(QString, address);
        QFETCH(QString, user);
        QFETCH(QString, password);
        QString why;
        const auto s = Storage::open(address, user, password, &why);
        QVERIFY2(s, qPrintable(why));
        QVERIFY(s->freeSpace() > 100 << 20);
        QVERIFY(s->makePath("x/y ü"));
        QVERIFY(s->writeAll("x/y ü/1.txt", "one"));
        QVERIFY(s->exists("x/y ü/1.txt") && !s->exists("x/2.txt"));
        QVERIFY(s->writeAll("x/2.txt", "two"));
        QVERIFY(!s->rename("x/2.txt", "x/y ü/1.txt"));
        QVERIFY(s->rename("x/2.txt", "x/y ü/2.txt"));
        QStringList l = s->list("x/y ü");
        l.sort();
        QCOMPARE(l, QStringList({"1.txt", "2.txt"}));
        QCOMPARE(s->list("x"), QStringList("y ü/"));
        char b[10];
        QCOMPARE(s->open("x/y ü/2.txt", Storage::Read)->read(1, b, 10), 2);
        QVERIFY(!s->open("x/none", Storage::Read));
        for (const char *f : {"x/y ü/1.txt", "x/y ü/2.txt", "x/y ü", "x"})
            QVERIFY2(s->remove(f), f);

        s->makePath("tape");
        s->writeAll("tape/live-000009.ts", "old");
        QElapsedTimer clock; clock.start();
        {
            Tape t(64 << 20, [&] { return Storage::open(address, user, password); }, "tape", 60 << 20);
            quint32 n = 0;
            for (int i = 0; i < 28; ++i) { // 100 MB at 40 MB/s
                fill(t, 20000, n);
                QTest::qWait(90);
            }
            QTRY_VERIFY_WITH_TIMEOUT(t.onStorage() && s->list("tape").size() >= 10, 15000);
            QVERIFY(!s->list("tape").contains("live-000009.ts") || t.begin() == 0);
            QVERIFY(t.end() - t.begin() > (50 << 20));
            clock.restart();
            for (qint64 o = t.begin(); o < t.end(); o += (t.end() - t.begin()) / 40 / 188 * 188)
                QCOMPARE(at(t, o), quint32(o / 188));
            qInfo("%s: 40 jumps in %lld ms, %lld MB kept", qPrintable(address.section('/', 0, 3)), clock.elapsed(), (t.end() - t.begin()) >> 20);
        }
        QVERIFY(!s->exists("tape")); // nothing stays behind
    }
    void hlsLists()
    {
        const QUrl base("http://h/a/list.m3u8?t=1");
        Hls::List l = Hls::parse("#EXTM3U\n#EXT-X-STREAM-INF:AVERAGE-BANDWIDTH=9,BANDWIDTH=100\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=900,CODECS=\"a,b\"\n/hi.m3u8\n", base);
        QCOMPARE(l.variant, QUrl("http://h/hi.m3u8"));
        QVERIFY(l.valid && l.plain && l.segments.isEmpty());
        l = Hls::parse("#EXTM3U\r\n#EXT-X-TARGETDURATION:4\r\n#EXT-X-MEDIA-SEQUENCE:7\r\n#EXTINF:3.5,x\r\n1.ts\r\n#EXTINF:4,\r\nhttp://o/2.ts\r\n", base);
        QCOMPARE(l.segments.size(), 2);
        QCOMPARE(l.segments[1].number, 8);
        QCOMPARE(l.segments[0].url, QUrl("http://h/a/1.ts"));
        QCOMPARE(l.target, 4.0);
        QVERIFY(!l.ended && l.variant.isEmpty());
        QVERIFY(!Hls::parse("#EXTM3U\n#EXT-X-KEY:METHOD=AES-128,URI=\"k\"\n#EXTINF:4,\n1.ts\n", base).plain);
        QVERIFY(!Hls::parse("#EXTM3U\n#EXT-X-MAP:URI=\"i.mp4\"\n#EXTINF:4,\n1.m4s\n", base).plain);
        QVERIFY(Hls::parse("#EXTM3U\n#EXT-X-ENDLIST\n", base).ended);
        QVERIFY(!Hls::parse("<html>", base).valid);
    }
    void feeding()
    {
        // A tiny server: a live channel, a channel in parts, a film, and one that is refused
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int lists = 0;
        QStringList agents;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, s, [&, s] {
                const QByteArray q = s->readAll(), path = q.split(' ').value(1);
                agents << QString::fromLatin1(q.mid(q.indexOf("User-Agent: ") + 12).split('\r')[0]);
                QByteArray ts;
                for (int i = 0; i < 1000; ++i)
                    ts += packet(0x100, i);
                const auto answer = [&](const QByteArray &body, bool length = true) {
                    s->write("HTTP/1.1 200 OK\r\nConnection: close\r\n" + (length ? "Content-Length: " + QByteArray::number(body.size()) + "\r\n" : QByteArray()) + "\r\n" + body);
                    s->disconnectFromHost();
                };
                if (path == "/live") answer(ts, false);
                else if (path == "/film") answer(ts);
                else if (path == "/l.m3u8") {
                    ++lists;
                    QByteArray b = "#EXTM3U\n#EXT-X-TARGETDURATION:1\n#EXT-X-MEDIA-SEQUENCE:" + QByteArray::number(lists) + "\n";
                    for (int i = 0; i < 4; ++i)
                        b += "#EXTINF:1,\ns" + QByteArray::number(lists + i) + "\n";
                    answer(b);
                } else if (path.startsWith("/s")) answer(ts);
                else { s->write("HTTP/1.1 503 Busy\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"); s->disconnectFromHost(); }
            });
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort());
        Feed feed;
        QSignalSpy lost(&feed, &Feed::lost), no(&feed, &Feed::unsuitable);
        auto t = std::make_shared<Tape>(64 << 20);
        feed.start(t, QUrl(base + "live"), "Agent", {});
        QTRY_COMPARE(lost.size(), 1);
        QCOMPARE(t->end(), 188000);
        QCOMPARE(agents.last(), "Agent");
        feed.start(t, QUrl(base + "film"), "A", {});
        QTRY_COMPARE(no.size(), 1);
        feed.start(t, QUrl(base + "busy"), "A", {});
        QTRY_COMPARE(lost.size(), 2);
        QCOMPARE(lost.last()[0].toInt(), 503);
        auto h = std::make_shared<Tape>(64 << 20);
        feed.start(h, QUrl(base + "l.m3u8"), "A", {});
        QTRY_COMPARE_WITH_TIMEOUT(h->end(), 5 * 188000, 5000); // three parts to begin with, then one with each list
        feed.stop();
        QTest::qWait(700);
        QVERIFY(h->end() <= 6 * 188000);
        QCOMPARE(lost.size(), 2);
        QCOMPARE(no.size(), 1);
    }
    void storageGone() // a tape whose storage never answers still works, only shorter
    {
        Tape t(16 << 20, [] { return std::shared_ptr<Storage>(); }, "tape", 1 << 30);
        quint32 n = 0;
        fill(t, 200000, n);
        QVERIFY(!t.onStorage());
        QCOMPARE(at(t, t.begin()), quint32(t.begin() / 188));
        QCOMPARE(at(t, t.end() - 188), n - 1);
    }

private:
    QTemporaryDir m_dir;
};
QTEST_GUILESS_MAIN(TestTape)
#include "test_tape.moc"
