#include "channelmodel.h"
#include "discord.h"
#include "epg.h"
#include "hdhr.h"
#include "headset.h"
#include "m3u.h"
#include "reminders.h"
#include "xtream.h"
#include <QtTest>

// moc loses its place in raw strings that hold web addresses, so these use single quotes.
static QByteArray json(const char *text) { return QByteArray(text).replace('\'', '"'); }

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
    void tunerDiscovery()
    {
        QCOMPARE(Hdhr::discoverRequest().toHex(), QByteArray("0002000c0104000000010204ffffffff4e507f35"));
        QVERIFY(Hdhr::discoverReply(Hdhr::discoverRequest()).isEmpty()); // our own broadcast, heard back
        QVERIFY(Hdhr::discoverReply("junk that is long enough").isEmpty());
        QCOMPARE(Hdhr::normaliseAddress(" 192.168.1.20 "), "http://192.168.1.20");
        QCOMPARE(Hdhr::normaliseAddress("http://192.168.1.20:80/lineup.json"), "http://192.168.1.20");
        QVERIFY(Hdhr::normaliseAddress("").isEmpty());
        QVERIFY(!Hdhr::parseDevice("{}", "http://x").isValid());
    }
    void tunerLineup()
    {
        QCOMPARE(Hdhr::channelId("5.1"), 50001);
        QCOMPARE(Hdhr::channelId("51"), 510000);
        QCOMPARE(Hdhr::channelId("x"), 0);
        const auto l = Hdhr::parseLineup(json("[{'GuideNumber':'10','GuideName':'B','URL':'http://t/v10','HD':1},{'GuideNumber':'5.1','GuideName':'A','URL':'http://t/v5.1','Favorite':1},{'GuideNumber':'6','GuideName':'C','URL':'http://t/v6','DRM':1}]"));
        QCOMPARE(l.size(), 2); // the protected one is left out
        QCOMPARE(l[0].number, "5.1");
        QCOMPARE(l[0].categories, QStringList("box"));
        QCOMPARE(l[1].categories, QStringList("hd"));
    }
    void tunerGuide()
    {
        const auto x = Hdhr::parseGuide("<tv><channel id='US1'><display-name>A</display-name><lcn>10</lcn><icon src='http://l'/></channel>"
            "<programme start='20261225210000 +0000' stop='20261225220000 +0000' channel='US1'><title>T</title></programme></tv>");
        QCOMPARE(x.guide.value("10").value(0).title, "T");
        QCOMPARE(x.logos.value("10"), "http://l");
        const auto j = Hdhr::parseGuide(json("[{'GuideNumber':'10','ImageURL':'http://l','Guide':[{'StartTime':100,'EndTime':200,'Title':'T','EpisodeTitle':'E','EpisodeNumber':'S2004E04'}]}]"));
        QCOMPARE(j.guide.value("10").value(0).stop, 200);
        QCOMPARE(j.guide.value("10").value(0).subtitle, "E");
        QCOMPARE(Epg::episodeLine(j.guide.value("10").value(0)), "S2004 E4 · E");
        QVERIFY(Hdhr::streamProblem("805 All Tuners In Use", 3).contains("3"));
        QVERIFY(Hdhr::streamProblem("", 3).isEmpty());
    }
    void playlist()
    {
        const auto p = M3u::parse("\xef\xbb\xbf#EXTM3U url-tvg=\"http://g/a.xml, http://g/b.xml\"\r\n"
            "#EXTINF:-1 tvg-id=\"b\" tvg-chno=\"5.1\" tvg-logo=\"http://l/b\" group-title=\"News;UK\",5.1 News, World\r\n"
            "#EXTVLCOPT:http-user-agent=Agent 1\r\n"
            "http://s/b?token=1\r\n"
            "#EXTINF:-1 channel-id=a channel-number=\"2\" tvg-name=\"A, B\",\n"
            "#EXTGRP:Sport\n"
            "rel/a.ts|User-Agent=X%20Y&Referer=http://r/\n"
            "#EXTINF:-1 tvg-chno=\"3\",Film\nhttp://s/movie/u/p/1.mkv\n"
            "#EXTINF:-1 tvg-chno=\"4\",Sneaky\nfile:///etc/passwd\n"
            "#EXTINF:-1 tvg-chno=\"4\",Sneaky\nav://v4l2:/dev/video0\n", QUrl("http://h/dir/list.m3u"));
        QVERIFY(p.valid);
        QCOMPARE(p.guideUrl, "http://g/a.xml");
        QCOMPARE(p.channels.size(), 2);
        const Channel a = p.channels[0], b = p.channels[1]; // sorted by number
        QCOMPARE(a.name, "A, B");
        QCOMPARE(a.url, "http://h/dir/rel/a.ts");
        QCOMPARE(a.userAgent, "X Y");
        QCOMPARE(a.referrer, "http://r/");
        QCOMPARE(a.epgId, "a");
        QCOMPARE(b.name, "News, World");
        QCOMPARE(b.number, "5.1");
        QCOMPARE(b.userAgent, "Agent 1");
        QCOMPARE(b.categories, QStringList({"group:News", "group:UK"}));
        QCOMPARE(p.categories.size(), 3);
    }
    void playlistIdsAreStable()
    {
        const QByteArray one = "#EXTM3U\n#EXTINF:-1,A\nhttp://s/1?t=1\n#EXTINF:-1,A\nhttp://s/2\n";
        const auto p = M3u::parse(one, {}), q = M3u::parse(QByteArray(one).replace("t=1", "t=2"), {});
        QCOMPARE(p.channels.size(), 2);
        QCOMPARE(p.channels[0].id, q.channels[0].id); // a new token is still the same channel
        QVERIFY(p.channels[0].id != p.channels[1].id && p.channels[0].id > 0);
        QCOMPARE(p.channels[1].number, "2"); // counted when the list has no numbers
    }
    void notAPlaylist()
    {
        QVERIFY(!M3u::parse("<html>Sign in</html>", {}).valid);
        QVERIFY(!M3u::parse("", {}).valid);
        QCOMPARE(M3u::parse("#EXTM3U\n#EXT-X-TARGETDURATION:6\n#EXTINF:6,\nseg1.ts\n", QUrl("http://s/live.m3u8")).channels.value(0).url, "http://s/live.m3u8");
        QCOMPARE(M3u::candidates("h/list.m3u").size(), 2);
        QCOMPARE(M3u::candidates("http://h/list.m3u").size(), 1);
        QVERIFY(M3u::candidates("file:///etc/passwd").isEmpty());
        QVERIFY(M3u::candidates(" ").isEmpty());
    }
    void guideNames()
    {
        const auto l = Epg::parseListing("<tv><channel id='x1'><display-name>BBC One</display-name><icon src='http://l'/></channel>"
            "<programme start='20261225210000 +0000' channel='x1'><title>T</title></programme></tv>");
        QCOMPARE(l.names.value(Epg::nameKey("bbc-one")), "x1");
        QCOMPARE(l.logos.value("x1"), "http://l");
        QCOMPARE(l.guide.value("x1").size(), 1);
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
    void reminders()
    {
        QList<Reminder> list;
        Reminders::add(list, {"iptv", 7, 2000, 3000, "7", "Seven", "", "Later", "", ""});
        Reminders::add(list, {"hdhr", 5, 1000, 2000, "5", "Five", "", "First", "S1 E2", "d"});
        Reminders::add(list, {"iptv", 6, 100, 200, "6", "Six", "", "Over", "", ""});
        QCOMPARE(list.first().title, "Over");
        list = Reminders::load(Reminders::save(list));
        QCOMPARE(list.size(), 3);
        QCOMPARE(list[1].subtitle, "S1 E2");
        QVERIFY(list[1].is("hdhr", 5, 1000) && !list[1].is("iptv", 5, 1000));
        QVERIFY(Reminders::takeDue(list, 1000 - Reminders::kLead - 1).isEmpty()); // drops the one that is over
        QCOMPARE(list.size(), 2);
        const QList<Reminder> due = Reminders::takeDue(list, 1500); // also when it began a while ago
        QCOMPARE(due.size(), 1);
        QCOMPARE(due[0].title, "First");
        QCOMPARE(list.size(), 1);
        QVERIFY(Reminders::load("nonsense").isEmpty() && Reminders::load("[{}]").isEmpty());
    }
    void searchAndHidden()
    {
        const auto channel = [](int id, const char *name) { Channel c; c.id = c.num = id; c.number = QString::number(id); c.name = name; c.epgId = c.number; return c; };
        const auto show = [](qint64 start, const char *title, const char *episode = "") { Programme p; p.start = start; p.stop = start + 100; p.title = title; p.subtitle = episode; return p; };
        ChannelModel m;
        m.setChannels({channel(1, "Star Movies"), channel(2, "News"), channel(3, "Other")});
        Listing l;
        l.guide["1"] = {show(0, "Star Trek"), show(900, "Star Trek")};
        l.guide["2"] = {show(950, "The Trek Report"), show(1200, "Star Trek", "Seth")};
        l.guide["3"] = {show(1100, "Stargate")};
        m.setGuide(l);
        auto hits = m.search(" trek  STAR ", 960);
        QCOMPARE(hits.size(), 2); // the first one is over
        QCOMPARE(hits[0].channel, 1);
        QCOMPARE(hits[1].programme.start, 1200);
        hits = m.search("star", 960);
        QCOMPARE(hits.size(), 4);
        QCOMPARE(hits[0].programme.start, 0); // channels first
        QCOMPARE(m.search("seth", 960).size(), 1);
        QCOMPARE(m.search("2", 960).value(0).channel, 2);
        QCOMPARE(m.search("star", 960, 2).size(), 2);
        QVERIFY(m.search("  ", 960).isEmpty());
        m.setHidden({1});
        QCOMPARE(m.count(), 2);
        QCOMPARE(m.rowOf(1), -1);
        QVERIFY(m.find(1));
        QCOMPARE(m.all().size(), 3);
        QCOMPARE(m.search("star", 960).size(), 2);
        m.setRecent({1, 3});
        m.setFilter("recent", "");
        QCOMPARE(m.count(), 1);
    }
    void episodes()
    {
        QCOMPARE(Epg::episodeLabel("S03E02"), "S3 E2");
        QCOMPARE(Epg::episodeLabel("2.1."), "S3 E2");
        QCOMPARE(Epg::episodeLabel(" 2 . 1/22 . 0/1 "), "S3 E2");
        QCOMPARE(Epg::episodeLabel(".5."), "E6");
        for (const char *odd : {"", "..", "EP02911629.0012", "2.", "1x05x", "S1"})
            QCOMPARE(Epg::episodeLabel(odd), "");
        Programme p;
        QCOMPARE(Epg::episodeLine(p), "");
        p.episode = "S3 E2";
        QCOMPARE(Epg::episodeLine(p), "S3 E2");
        const QJsonObject a = Discord::presence({{"title", "T"}, {"episode", "S3 E2 · Seth"}, {"channel", "Bedtime Favs"},
                                                 {"synopsis", QString("word ").repeated(60)}})["activity"].toObject();
        QCOMPARE(a["state"].toString(), "S3 E2 · Seth · Bedtime Favs");
        QVERIFY(a["assets"].toObject()["large_text"].toString().endsWith("word…"));
        QVERIFY(a["assets"].toObject()["large_text"].toString().size() <= 128);
        const QJsonObject b = Discord::presence({{"episode", QString("name ").repeated(60)}, {"channel", QString(200, 'c')}})["activity"].toObject();
        QVERIFY(b["state"].toString().size() <= 128);
    }
    void discord()
    {
        const QByteArray f = Discord::frame(1, {{"a", 1}});
        QCOMPARE(f.left(8), QByteArray("\x01\0\0\0\x07\0\0\0", 8));
        QCOMPARE(f.mid(8), json("{'a':1}"));
        QVERIFY(Discord::presence({})["activity"].isNull());
        const QJsonObject shown = Discord::presence({{"title", QString(200, 'x')}, {"channel", "Q"}, {"start", 100}, {"stop", 200}})["activity"].toObject();
        QCOMPARE(shown["details"].toString().size(), 128);
        QCOMPARE(shown["state"].toString().size(), 2);
        QCOMPARE(shown["timestamps"].toObject()["end"].toInteger(), 200000);
        const QJsonObject vague = Discord::presence({{"start", 100}})["activity"].toObject();
        QVERIFY(!vague.contains("details") && !vague.contains("state"));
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
