#pragma once
#include "storage.h"
#include <QUrl>

// A file of a web server that answers to ranges, such as Zapframe's recorder. It may still be growing. Reads ahead,
// so that it also flows from far away.
std::unique_ptr<StorageFile> openHttpFile(const QUrl &url, const QByteArray &token); // null if it isn't there
