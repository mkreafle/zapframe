#pragma once
#include <QString>
#include <QStringList>
#include <memory>

// Files on this device or on a network share. Every call blocks, so none of them belong on the main thread.
class StorageFile
{
public:
    virtual ~StorageFile() = default; // closes
    virtual qint64 read(qint64 at, char *to, qint64 most) = 0; // bytes read, 0 at the end, -1 on error
    virtual qint64 size() = 0; // -1 on error
    virtual bool write(qint64 at, const char *from, qint64 size) = 0;
    virtual void settle() {} // returns once a power cut can't take what was written
};

class Storage
{
public:
    enum Mode { Read, Write, Append }; // Write starts an empty file, Append keeps what is there
    virtual ~Storage() = default;
    // Paths are relative to the folder this storage was opened with, with / between the parts.
    virtual std::unique_ptr<StorageFile> open(const QString &path, Mode mode) = 0;
    virtual bool makePath(const QString &path) = 0; // with its parents; fine if it is there
    virtual bool remove(const QString &path) = 0;
    virtual bool rename(const QString &from, const QString &to) = 0; // never replaces a file
    virtual bool exists(const QString &path) = 0;
    virtual QStringList list(const QString &path) = 0; // folders end in /
    virtual qint64 freeSpace() = 0; // -1 if unknown

    bool writeAll(const QString &path, const QByteArray &data);

    // The address is a folder, or smb://server/share/folder. Null, with a reason in words, if it can't be used.
    // One object is for one thread at a time.
    static std::shared_ptr<Storage> open(const QString &address, const QString &user, const QString &password, QString *problem = nullptr);
    static bool isNetwork(const QString &address) { return address.startsWith(u"smb://", Qt::CaseInsensitive); }
    // Accepts smb://server/share, \\server\share and //server/share; empty if it is none of these.
    static QString networkAddress(const QString &typed);
    static QString safeName(const QString &name); // usable as a file name anywhere, also on Windows shares
};
