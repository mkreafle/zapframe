#pragma once
#include "xtream.h"

// M3U playlists of live channels. No I/O here so it is easy to test.
namespace M3u {
struct Playlist {
    QList<Channel> channels;
    QList<Category> categories; // in the order they first appear
    QString guideUrl;           // the guide the playlist names, if any
    bool valid = false;         // it was a playlist at all, even if nothing in it is live
};
QList<QUrl> candidates(const QString &input); // addresses to try for what someone typed; empty if unusable
Playlist parse(const QByteArray &data, const QUrl &base); // base resolves relative addresses
}
