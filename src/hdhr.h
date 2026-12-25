#pragma once
#include "epg.h"
#include "xtream.h"

// Pure helpers for SiliconDust HDHomeRun tuners; no I/O here so they are easy to test.
namespace Hdhr {
struct Device {
    QString id, name, auth, baseUrl;
    int tuners = 0;
    bool isValid() const { return !baseUrl.isEmpty(); }
};
struct Listing {
    Guide guide;                  // keyed by channel number
    QHash<QString, QString> logos; // channel number -> picture
};

constexpr quint16 kPort = 65001;
QByteArray discoverRequest();
QString discoverReply(const QByteArray &datagram); // the tuner's base URL, or empty
QString normaliseAddress(const QString &input);    // empty if unusable
Device parseDevice(const QByteArray &json, const QString &baseUrl);
int channelId(const QString &number); // "5.1" and "51" stay apart; 0 if invalid
QList<Channel> parseLineup(const QByteArray &json);
QUrl guideUrl(const Device &d, bool full); // full is XMLTV for days ahead, otherwise JSON for hours
Listing parseGuide(const QByteArray &data); // either of the two
QString streamProblem(const QByteArray &errorHeader, int tuners);
}
