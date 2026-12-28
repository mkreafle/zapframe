#include "httpfile.h"
#include "remote.h"
#include "server.h"
#include "station.h"
#include <QtConcurrentRun>
#include <QtTest>

// The recorder that runs by itself, with Zapframe's own client talking to it.
class TestServer : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_count = 0;
    QString fresh() { const QString d = m_dir.filePath(QString::number(++m_count)); QDir().mkpath(d + "/tv"); return d; }
    static QString address(const Server &s) { return QStringLiteral("http://127.0.0.1:%1").arg(s.port()); }
    static QString pair(Remote &r, const Server &s, const QString &code)
    {
        QString problem = "none yet", token;
        r.pair(address(s), code, [&](const QString &p, const QString &t) { problem = p; token = t; });
        [&] { QTRY_VERIFY(problem != "none yet"); }();
        return token.isEmpty() ? problem : token;
    }
    static QString post(Remote &r, const QString &path, const QJsonObject &o)
    {
        QString out = "none yet";
        r.post(path, o, [&](const QString &p) { out = p; });
        [&] { QTRY_VERIFY(out != "none yet"); }();
        return out;
    }

    // Reading waits, and the server is on this thread.
    template<typename F> static auto aside(F f)
    {
        auto future = QtConcurrent::run(f);
        while (!future.isFinished())
            QTest::qWait(1);
        return future.takeResult();
    }

private slots:
    void pairing()
    {
        const QString d = fresh();
        Server s(d + "/config", d + "/tv");
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        Remote r;
        QCOMPARE(s.code().size(), 6);
        const auto page = [&] {
            QNetworkAccessManager net;
            QNetworkReply *reply = net.get(QNetworkRequest(QUrl(address(s) + "/")));
            [&] { QTRY_VERIFY(reply->isFinished()); }();
            return QString::fromUtf8(reply->readAll());
        };
        QVERIFY(page().contains(s.code())); // for the first device only
        const QString code = s.code(), wrong = code == "000000" ? "111111" : "000000";
        r.use(address(s), "nonsense");
        QVERIFY(post(r, "/stop", {{"id", "x"}}).contains("isn't paired"));
        QTest::qWait(100);
        QVERIFY(!r.reached());
        QVERIFY(pair(r, s, wrong).contains("isn't the code"));
        const QString token = pair(r, s, code);
        QCOMPARE(token.size(), 64);
        QVERIFY(s.code() != code); // another one for the next device
        QVERIFY(page().contains("Zapframe Recorder") && !page().contains(s.code()));
        r.use(address(s), token);
        QTRY_VERIFY(r.reached());
        QFile f(d + "/config/recorder.json");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains(token.toUtf8()));
        QCOMPARE(f.permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        for (int i = 0; i < 5; ++i)
            pair(r, s, s.code() == wrong ? "222222" : wrong);
        QVERIFY(pair(r, s, s.code()).contains("Too many")); // even the right one
        QCOMPARE(post(r, "/unpair", {}), QString());
        QVERIFY(post(r, "/stop", {}).contains("isn't paired"));
    }

    void awayFromHome()
    {
        const QString d = fresh();
        Server s(d + "/config", d + "/tv"), stranger(d + "/other", d + "/tv");
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        QVERIFY(stranger.listen(0, QHostAddress::LocalHost));
        qputenv("ZAPFRAME_ADDRESS", address(s).toUtf8());
        Remote r;
        const QString token = pair(r, s, s.code()), home = QStringLiteral("http://127.0.0.1:1"); // nothing answers there
        r.use(address(s), token);
        QTRY_VERIFY(r.reached());
        QCOMPARE(r.away(), address(s));
        const QString id = r.id();
        QVERIFY(!id.isEmpty());
        r.use(home, token, address(s), id);
        QTRY_VERIFY(r.reached());
        QCOMPARE(r.address(), address(s));
        QCOMPARE(r.other(), home); // and back again later
        r.use(home, token, address(stranger), id); // another recorder doesn't get the token
        QTest::qWait(300);
        QVERIFY(!r.reached());
        QCOMPARE(r.address(), home);
        qputenv("ZAPFRAME_ADDRESS", "tower");
        r.use(address(s), token);
        QTRY_VERIFY(r.reached());
        QCOMPARE(r.other(), QStringLiteral("http://tower:%1").arg(s.port()));
        qunsetenv("ZAPFRAME_ADDRESS");
    }

    void severalDevices()
    {
        const QString d = fresh();
        QString first, second;
        {
            Server s(d + "/config", d + "/tv");
            QVERIFY(s.listen(0, QHostAddress::LocalHost));
            Remote a, b;
            first = pair(a, s, s.code());
            a.use(address(s), first);
            QTRY_VERIFY(a.reached());
            QCOMPARE(a.code(), s.code()); // the first one can let the second in
            second = pair(b, s, a.code());
            QCOMPARE(second.size(), 64);
            QVERIFY(second != first);
        }
        Server s(d + "/config", d + "/tv"); // both are still known after a restart
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        Remote a, b;
        a.use(address(s), first);
        b.use(address(s), second);
        QTRY_VERIFY(a.reached() && b.reached());
        QCOMPARE(a.devices().size(), 2);
        QString other;
        for (const QVariant &v : a.devices())
            if (!v.toMap()["you"].toBool())
                other = v.toMap()["id"].toString();
        QCOMPARE(other.size(), 12);
        QVERIFY(!second.startsWith(other)); // it says nothing about the token
        QCOMPARE(post(a, "/unpair", {{"device", other}}), QString());
        QCOMPARE(a.devices().size(), 1);
        QVERIFY(a.devices()[0].toMap()["you"].toBool());
        b.refresh();
        QTRY_VERIFY(b.refused());
        a.refresh();
        QTest::qWait(100);
        QVERIFY(a.reached());
    }

    void addresses()
    {
        QCOMPARE(Remote::normaliseAddress(" tower "), "http://tower:47853");
        QCOMPARE(Remote::normaliseAddress("10.1.1.1:99/x?y"), "http://10.1.1.1:99");
        QCOMPARE(Remote::normaliseAddress("https://tv.example.org"), "https://tv.example.org");
        QCOMPARE(Remote::normaliseAddress("ftp://x"), "");
        QCOMPARE(Remote::normaliseAddress(""), "");
    }

    void recordAndPlay()
    {
        Station tv;
        const QString d = fresh();
        QString token, id;
        QByteArray played;
        {
            Server s(d + "/config", d + "/tv");
            QVERIFY(s.listen(0, QHostAddress::LocalHost));
            Remote r;
            r.setClose(true);
            token = pair(r, s, s.code());
            r.use(address(s), token);
            QCOMPARE(post(r, "/settings", {{"margin", 0}}), QString());
            Recording x;
            x.source = "m3u"; x.channel = 12345; x.number = "5"; x.name = "five";
            x.programme.title = "Show"; x.programme.episode = "S1 E1";
            x.programme.start = QDateTime::currentSecsSinceEpoch(); x.programme.stop = x.programme.start + 6;
            QVERIFY(post(r, "/record", x.toJson()).contains("doesn't have this TV source"));
            QCOMPARE(post(r, "/sources", {{"m3u", QJsonObject{{"url", tv.url("list.m3u").toString()}, {"epgUrl", "http://user:secret@127.0.0.1:1/x"}}}}), QString());
            QTRY_COMPARE(post(r, "/record", x.toJson()), QString()); // once it has loaded the list; found by its name
            QTRY_VERIFY(!r.recordings().isEmpty());
            id = r.recordings()[0].id;
            QVERIFY(r.recordings()[0].channel != 12345);
            QCOMPARE(r.recordings()[0].name, "Five");
            QVERIFY(r.recordings()[0].stream.url.isEmpty()); // not for anybody else to know
            QTRY_COMPARE(r.recordings()[0].state, Recording::Running);
            QTest::qWait(1500);

            // Watched while it is still being recorded
            const QUrl url(address(s) + "/recordings/" + id + "/video.ts");
            QVERIFY(!aside([&] { return openHttpFile(url, "nonsense"); }));
            QVERIFY(!aside([&] { return openHttpFile(QUrl(address(s) + "/recordings/..%2f..%2fconfig/video.ts"), token.toUtf8()); }));
            const auto f = aside([&] { return openHttpFile(url, token.toUtf8()); });
            QVERIFY(f);
            const qint64 before = aside([&] { return f->size(); });
            QVERIFY(before > 188000);
            QByteArray b(100000, 0);
            while (r.recordings()[0].state == Recording::Running || played.size() < aside([&] { return f->size(); })) {
                const qint64 n = aside([&] { return f->read(played.size(), b.data(), b.size()); });
                QVERIFY(n >= 0);
                played += b.first(n);
                QTest::qWait(n ? 0 : 50);
            }
            QVERIFY(played.size() > before);
            QCOMPARE(aside([&] { return f->read(188 * 1000, b.data(), 188); }), 188); // back
            QCOMPARE(b.first(188), played.mid(188 * 1000, 188));
            QTRY_COMPARE(r.recordings()[0].state, Recording::Done);
            QCOMPARE(post(r, "/position", {{"id", id}, {"seconds", 4}}), QString());
        }
        QFile f(d + "/tv/Shows/Show/Season 01/Show - S01E01.ts");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), played);
        // It is all there after a restart, and the device is still welcome.
        Server s(d + "/config", d + "/tv");
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        Remote r;
        r.use(address(s), token);
        QTRY_VERIFY(r.reached());
        QCOMPARE(r.recordings()[0].position, 4);
        QVERIFY(r.sources().contains("m3u"));
        QTRY_COMPARE(r.sources()["m3u"].toObject()["channels"].toInt(), 2);
        QCOMPARE(post(r, "/delete", {{"id", id}}), QString());
        QTRY_VERIFY(!f.exists());
        QCOMPARE(post(r, "/sources", {{"m3u", QJsonValue::Null}}), QString());
        QVERIFY(r.sources().isEmpty());
    }

    void converting() // what somebody watches keeps its file, the rest gets a new one
    {
        const QString d = fresh();
        QJsonArray plan;
        for (const QString &n : {QStringLiteral("a"), QStringLiteral("b")}) {
            QDir().mkpath(d + "/tv/Movies/" + n);
            QProcess p;
            p.start("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "testsrc2=s=160x120:r=25:d=6", "-c:v", "mpeg2video", "-f", "mpegts", d + "/tv/Movies/" + n + '/' + n + ".ts"});
            if (!p.waitForFinished(20000) || p.exitCode())
                QSKIP("needs ffmpeg");
            Recording r;
            r.id = n; r.state = Recording::Done; r.path = "Movies/" + n + '/' + n; r.scanned = r.convert = true;
            plan << r.toJson();
        }
        QDir().mkpath(d + "/config");
        QFile f(d + "/config/recordings.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{"recordings", plan}}).toJson());
        f.close();
        Server s(d + "/config", d + "/tv");
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        Remote r;
        r.setClose(true);
        const QString token = pair(r, s, s.code());
        r.use(address(s), token);
        const auto open = [&](const QString &file) { return aside([&] { return openHttpFile(QUrl(address(s) + "/recordings/" + file), token.toUtf8()); }); };
        QVERIFY(open("a/video.ts"));
        QVERIFY(!open("a/video.mkv"));
        QCOMPARE(post(r, "/settings", {{"margin", 2}}), QString());
        QVERIFY(!r.setting("convert").toBool(true)); // off unless somebody wants it
        QCOMPARE(post(r, "/settings", {{"convert", true}}), QString());
        QCOMPARE(r.setting("margin").toInt(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(r.find("b")->kind, "mkv", 15000);
        QTRY_VERIFY(!QFile::exists(d + "/tv/Movies/b/b.ts"));
        QVERIFY(!open("b/video.ts"));
        const auto made = open("b/video.mkv");
        QVERIFY(made);
        QCOMPARE(aside([&] { return made->size(); }), QFileInfo(d + "/tv/Movies/b/b.mkv").size());
        QTest::qWait(1500);
        QCOMPARE(r.find("a")->kind, "ts");
        QVERIFY(QFile::exists(d + "/tv/Movies/a/a.ts"));
    }

    void nonsense() // whatever arrives, it stays up
    {
        const QString d = fresh();
        Server s(d + "/config", d + "/tv");
        QVERIFY(s.listen(0, QHostAddress::LocalHost));
        const auto send = [&](const QByteArray &what) {
            QTcpSocket c;
            c.connectToHost(QHostAddress::LocalHost, s.port());
            c.write(what);
            QByteArray all;
            for (int i = 0; i < 40 && c.state() != QAbstractSocket::UnconnectedState && all.isEmpty(); ++i) {
                QTest::qWait(10);
                all += c.readAll();
            }
            return all;
        };
        QVERIFY(send("GET / HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 200"));
        QVERIFY(send("GET /state HTTP/1.1\r\n\r\n").startsWith("HTTP/1.1 401"));
        QVERIFY(send("x\r\n\r\n").startsWith("HTTP/1.1 400"));
        QVERIFY(send("POST /pair HTTP/1.1\r\nContent-Length: -5\r\n\r\n").startsWith("HTTP/1.1 400"));
        QVERIFY(send("POST /pair HTTP/1.1\r\nContent-Length: 99999999999\r\n\r\n").startsWith("HTTP/1.1 400"));
        QVERIFY(send("POST /pair HTTP/1.1\r\nContent-Length: 3\r\n\r\n[[[").startsWith("HTTP/1.1 403"));
        QCOMPARE(send(QByteArray(20000, 'a')), QByteArray());
        QVERIFY(send("GET /zapframe HTTP/1.1\r\n\r\n").contains("zapframeRecorder"));
    }
};
QTEST_GUILESS_MAIN(TestServer)
#include "test_server.moc"
