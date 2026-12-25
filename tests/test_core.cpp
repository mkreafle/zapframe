#include "epg.h"
#include "headset.h"
#include "xtream.h"
#include <QtTest>

class TestCore : public QObject
{
    Q_OBJECT
private slots:
    void times()
    {
        QCOMPARE(Epg::parseTime(u"20261225210000 +0000"), 1798232400);
        QCOMPARE(Epg::parseTime(u"20261225160000 -0500"), 1798232400);
        QCOMPARE(Epg::parseTime(u"202612252100"), 1798232400);
        QCOMPARE(Epg::parseTime(u"garbage"), 0);
        QCOMPARE(Epg::parseTime(u"20261399210000 +0000"), 0);
    }
    void guide()
    {
        const QByteArray xml = R"(<tv><channel id="1"><display-name>x</display-name></channel>
<programme start="20261225213000 +0000" stop="20261225220000 +0000" channel="1"><title>B</title></programme>
<programme start="20261225210000 +0000" stop="20261225214500 +0000" channel="1"><title>A &amp; co</title><desc>d</desc><category>c</category></programme>
<programme start="20261225220000 +0000" channel="1"><title>C</title></programme></tv>)";
        QString error;
        const Guide g = Epg::parse(xml, &error);
        QVERIFY(error.isEmpty());
        const auto l = g.value("1");
        QCOMPARE(l.size(), 3);
        QCOMPARE(l[0].title, "A & co");
        QCOMPARE(l[0].stop, l[1].start); // overlap trimmed
        QCOMPARE(l[2].stop, l[2].start + 1800); // missing stop filled in
        QCOMPARE(Epg::indexAt(l, l[0].start), 0);
        QCOMPARE(Epg::indexAt(l, l[1].start), 1);
        QCOMPARE(Epg::indexAt(l, l[0].start - 1), -1);
        QCOMPARE(Epg::indexAt(l, l[2].stop), -1);
    }
    void truncatedGuideKeepsWhatWasRead()
    {
        QString error;
        const Guide g = Epg::parse("<tv><programme start='20261225210000 +0000' channel='1'><title>A</title></programme><programme start='2026", &error);
        QCOMPARE(g.value("1").size(), 1);
        QVERIFY(!error.isEmpty());
    }
    void servers()
    {
        QCOMPARE(Xtream::normaliseServer(" https://tv.example.com/ "), "https://tv.example.com");
        QCOMPARE(Xtream::normaliseServer("tv.example.com:8080"), "https://tv.example.com:8080");
        QCOMPARE(Xtream::normaliseServer("http://h:80/get.php?username=a&password=b"), "http://h:80");
        QVERIFY(Xtream::normaliseServer("ftp://x").isEmpty());
        QVERIFY(Xtream::normaliseServer("").isEmpty());
    }
    void urlsEscapeCredentials()
    {
        const Account a{"https://h", "a b", "p/w&?", {}};
        QCOMPARE(Xtream::streamUrl(a, 5, "ts").toEncoded(), "https://h/live/a%20b/p%2Fw%26%3F/5.ts");
        QVERIFY(Xtream::apiUrl(a, "x").toEncoded().contains("password=p%2Fw%26%3F&action=x"));
    }
    void channels()
    {
        const auto l = Xtream::parseChannels(R"([{"num":"53","stream_id":"525","name":"B","stream_icon":null,"category_id":"1","category_ids":[1,2]},{"num":51,"stream_id":523,"name":"A","epg_channel_id":"51"},{"name":"no id"}])");
        QCOMPARE(l.size(), 2);
        QCOMPARE(l[0].id, 523);
        QCOMPARE(l[1].categories, QStringList({"1", "2"}));
        QVERIFY(l[1].logo.isEmpty());
    }
    void headsetGrace()
    {
        WornFilter f;
        QVERIFY(f.update(true, 60000));
        QVERIFY(f.update(false, 61000));
        QVERIFY(f.update(false, 69999)); // under 10 s off: nothing happens
        QVERIFY(f.update(true, 70500));  // back on, so the clock starts over
        QVERIFY(f.update(false, 80499));
        QVERIFY(!f.update(false, 80500)); // 10 s off
        QVERIFY(f.update(true, 90000));  // holds again at once
        QVERIFY(!f.update(false, 100000));
        f.touch(101000); // a button press counts as being there
        QVERIFY(f.update(false, 110999));
        QVERIFY(!f.update(false, 111000));
        WornFilter blind; // never saw anyone: not to be trusted
        QVERIFY(blind.update(false, 999999));
    }
    void logins()
    {
        QVERIFY(Xtream::loginError(R"({"user_info":{"auth":1,"status":"Active"}})").isEmpty());
        QVERIFY(!Xtream::loginError(R"({"user_info":{"auth":0}})").isEmpty());
        QVERIFY(!Xtream::loginError(R"({"user_info":{"auth":"1","status":"Expired"}})").isEmpty());
        QVERIFY(!Xtream::loginError("<html>").isEmpty());
    }
};
QTEST_APPLESS_MAIN(TestCore)
#include "test_core.moc"
