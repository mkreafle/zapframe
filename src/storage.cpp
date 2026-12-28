#include "storage.h"
#include <unistd.h>
#include <QDir>
#include <QFile>
#include <QStorageInfo>
#include <QUrl>
#include <cerrno>
#include <cstdint>
#include <ctime>
#include <fcntl.h>
#include <smb2/smb2.h>
#include <smb2/libsmb2.h>

namespace {

class LocalFile : public StorageFile
{
public:
    explicit LocalFile(const QString &path) : file(path) {}
    qint64 read(qint64 at, char *to, qint64 most) override { return file.seek(at) ? file.read(to, most) : -1; }
    bool write(qint64 at, const char *from, qint64 size) override { return file.seek(at) && file.write(from, size) == size && file.flush(); }
    qint64 size() override { return file.size(); }
    void settle() override { fsync(file.handle()); }
    QFile file;
};

class LocalStorage : public Storage
{
public:
    explicit LocalStorage(const QString &root) : m_dir(root) {}
    std::unique_ptr<StorageFile> open(const QString &path, Mode mode) override
    {
        auto f = std::make_unique<LocalFile>(m_dir.filePath(path));
        return f->file.open(mode == Read ? QIODevice::ReadOnly : mode == Append ? QIODevice::ReadWrite : QIODevice::ReadWrite | QIODevice::Truncate) ? std::move(f) : nullptr;
    }
    bool makePath(const QString &path) override { return m_dir.mkpath(path); }
    bool remove(const QString &path) override { return QFileInfo(m_dir.filePath(path)).isDir() ? m_dir.rmdir(path) : m_dir.remove(path); }
    bool rename(const QString &from, const QString &to) override { return !exists(to) && m_dir.rename(from, to); }
    bool exists(const QString &path) override { return m_dir.exists(path); }
    QStringList list(const QString &path) override
    {
        QStringList out;
        for (const QFileInfo &i : QDir(m_dir.filePath(path)).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot))
            out << i.fileName() + (i.isDir() ? "/" : "");
        return out;
    }
    qint64 freeSpace() override { return QStorageInfo(m_dir).bytesAvailable(); }

private:
    QDir m_dir;
};

// A connection to a share. It is made again by itself after the server or the network was away.
class SmbStorage : public Storage, public std::enable_shared_from_this<SmbStorage>
{
public:
    SmbStorage(const QUrl &address, const QString &user, const QString &password)
        : m_server(address.host().toUtf8()), m_user(user.toUtf8()), m_password(password.toUtf8())
    {
        if (address.port() > 0)
            m_server += ':' + QByteArray::number(address.port());
        const QStringList parts = address.path().split(u'/', Qt::SkipEmptyParts);
        m_share = parts.value(0).toUtf8();
        m_folder = parts.mid(1).join(u'/');
    }
    ~SmbStorage() override { drop(); }

    bool connect()
    {
        if (m_smb)
            return true;
        if (m_failedAt && time(nullptr) - m_failedAt < 3) // don't let every single call wait for a server that is off
            return false;
        m_smb = smb2_init_context();
        if (!m_smb)
            return false;
        ++m_session;
        smb2_set_timeout(m_smb, 15);
        smb2_set_security_mode(m_smb, SMB2_NEGOTIATE_SIGNING_ENABLED);
        if (!m_password.isEmpty())
            smb2_set_password(m_smb, m_password.constData());
        const int rc = smb2_connect_share(m_smb, m_server.constData(), m_share.constData(), m_user.isEmpty() ? "guest" : m_user.constData());
        if (rc < 0) {
            const QByteArray said = smb2_get_error(m_smb);
            problem = said.contains("LOGON_FAILURE") || said.contains("ACCESS_DENIED") || rc == -EACCES
                ? QStringLiteral("The server rejected that username or password.")
                : said.contains("BAD_NETWORK_NAME") ? QStringLiteral("There is no share named %1 on that server.").arg(QString::fromUtf8(m_share))
                                                    : QStringLiteral("Couldn't reach that server. Check the address and your network.");
            smb2_destroy_context(m_smb);
            m_smb = nullptr;
            m_failedAt = time(nullptr);
            return false;
        }
        m_failedAt = 0;
        return true;
    }
    void drop()
    {
        if (!m_smb)
            return;
        smb2_disconnect_share(m_smb);
        smb2_destroy_context(m_smb); // open files go with it
        m_smb = nullptr;
        ++m_session;
    }
    // Errors from the server itself leave the connection as it is; anything else means that it is gone.
    static bool broken(int rc)
    {
        switch (-rc) {
        case ENOENT: case EEXIST: case EACCES: case EPERM: case ENOTDIR: case EISDIR: case ENOTEMPTY: case ENOSPC: case EINVAL: case EBUSY: case ENODATA:
            return false;
        default: return rc < 0;
        }
    }
    template<typename F> int call(F &&f)
    {
        int rc = -EIO;
        for (int attempt = 0; attempt < 2; ++attempt) {
            if (!connect())
                return -EIO;
            rc = f(m_smb);
            if (!broken(rc))
                return rc;
            drop();
        }
        return rc;
    }
    QByteArray full(const QString &path) const
    {
        const QString clean = QDir::cleanPath(m_folder + u'/' + path);
        return (clean == u"." ? QString() : clean.startsWith(u'/') ? clean.mid(1) : clean).toUtf8();
    }

    class File : public StorageFile
    {
    public:
        File(std::shared_ptr<SmbStorage> s, const QByteArray &path, Mode mode) : m_s(std::move(s)), m_path(path), m_mode(mode) {}
        ~File() override
        {
            if (m_f && m_session == m_s->m_session)
                smb2_close(m_s->m_smb, m_f);
        }
        int open(smb2_context *smb, bool again)
        {
            if (m_f && m_session == m_s->m_session)
                return 0;
            m_f = smb2_open(smb, m_path.constData(), m_mode == Read ? O_RDONLY : again ? O_RDWR : m_mode == Append ? O_RDWR | O_CREAT : O_RDWR | O_CREAT | O_TRUNC);
            m_session = m_s->m_session;
            if (m_f)
                return 0;
            const int rc = smb2_get_nterror(smb);
            return rc ? -nterror_to_errno(rc) : -EIO;
        }
        bool start() { return m_s->call([this](smb2_context *smb) { return open(smb, false); }) >= 0; }
        qint64 size() override
        {
            smb2_stat_64 st{};
            const int rc = m_s->call([&](smb2_context *smb) { const int rc = open(smb, true); return rc < 0 ? rc : smb2_fstat(smb, m_f, &st); });
            return rc < 0 ? -1 : qint64(st.smb2_size);
        }
        qint64 read(qint64 at, char *to, qint64 most) override
        {
            qint64 done = 0;
            while (done < most) {
                const int n = m_s->call([&](smb2_context *smb) {
                    if (const int rc = open(smb, true); rc < 0)
                        return rc;
                    return smb2_pread(smb, m_f, reinterpret_cast<uint8_t *>(to + done), uint32_t(qMin<qint64>(most - done, smb2_get_max_read_size(smb))), at + done);
                });
                if (n < 0)
                    return done ? done : -1;
                if (!n)
                    break;
                done += n;
            }
            return done;
        }
        bool write(qint64 at, const char *from, qint64 size) override
        {
            for (qint64 done = 0; done < size;) {
                const int n = m_s->call([&](smb2_context *smb) {
                    if (const int rc = open(smb, true); rc < 0)
                        return rc;
                    return smb2_pwrite(smb, m_f, reinterpret_cast<const uint8_t *>(from + done), uint32_t(qMin<qint64>(size - done, smb2_get_max_write_size(smb))), at + done);
                });
                if (n <= 0)
                    return false;
                done += n;
            }
            return true;
        }

    private:
        std::shared_ptr<SmbStorage> m_s;
        QByteArray m_path;
        Mode m_mode;
        smb2fh *m_f = nullptr;
        int m_session = -1;
    };

    std::unique_ptr<StorageFile> open(const QString &path, Mode mode) override
    {
        auto f = std::make_unique<File>(shared_from_this(), full(path), mode);
        return f->start() ? std::move(f) : nullptr;
    }
    int kind(const QByteArray &path) // -1 missing, 0 file, 1 folder
    {
        if (path.isEmpty())
            return connect() ? 1 : -1;
        smb2_stat_64 st{};
        const int rc = call([&](smb2_context *smb) { return smb2_stat(smb, path.constData(), &st); });
        return rc < 0 ? -1 : st.smb2_type == SMB2_TYPE_DIRECTORY;
    }
    bool makePath(const QString &path) override
    {
        QByteArray p;
        const QList<QByteArray> parts = full(path).split('/');
        for (const QByteArray &part : parts) {
            if (part.isEmpty())
                continue;
            p += (p.isEmpty() ? "" : "/") + part;
            if (kind(p) == 1)
                continue;
            if (call([&](smb2_context *smb) { return smb2_mkdir(smb, p.constData()); }) < 0 && kind(p) != 1)
                return false;
        }
        return connect();
    }
    bool remove(const QString &path) override
    {
        const QByteArray p = full(path);
        const bool folder = kind(p) == 1;
        return call([&](smb2_context *smb) { return folder ? smb2_rmdir(smb, p.constData()) : smb2_unlink(smb, p.constData()); }) >= 0
            || (connect() && kind(p) < 0); // the answer can get lost after it was done
    }
    bool rename(const QString &from, const QString &to) override
    {
        const QByteArray a = full(from), b = full(to);
        if (kind(b) >= 0 || kind(a) < 0)
            return false;
        return call([&](smb2_context *smb) { return smb2_rename(smb, a.constData(), b.constData()); }) >= 0 || (kind(b) >= 0 && kind(a) < 0);
    }
    bool exists(const QString &path) override { return kind(full(path)) >= 0; }
    QStringList list(const QString &path) override
    {
        QStringList out;
        const QByteArray p = full(path);
        call([&](smb2_context *smb) {
            smb2dir *dir = smb2_opendir(smb, p.constData());
            if (!dir)
                return -ENOENT;
            while (const smb2dirent *e = smb2_readdir(smb, dir))
                if (qstrcmp(e->name, ".") && qstrcmp(e->name, ".."))
                    out << QString::fromUtf8(e->name) + (e->st.smb2_type == SMB2_TYPE_DIRECTORY ? "/" : "");
            smb2_closedir(smb, dir);
            return 0;
        });
        return out;
    }
    qint64 freeSpace() override
    {
        struct smb2_statvfs v{};
        const QByteArray p = full({});
        return call([&](smb2_context *smb) { return smb2_statvfs(smb, p.constData(), &v); }) < 0 ? -1 : qint64(v.f_bavail) * qint64(v.f_bsize);
    }

    QString problem;

private:
    friend class File;
    QByteArray m_server, m_share, m_user, m_password;
    QString m_folder;
    smb2_context *m_smb = nullptr;
    int m_session = 0;
    time_t m_failedAt = 0;
};
}

std::shared_ptr<Storage> Storage::open(const QString &address, const QString &user, const QString &password, QString *problem)
{
    QString why;
    std::shared_ptr<Storage> out;
    if (isNetwork(address)) {
        const QUrl url(networkAddress(address), QUrl::TolerantMode);
        if (!url.isValid() || url.host().isEmpty() || url.path().size() < 2) {
            why = QStringLiteral("Enter the share's address, such as smb://server/share");
        } else {
            auto s = std::make_shared<SmbStorage>(url, user, password);
            if (!s->connect())
                why = s->problem.isEmpty() ? QStringLiteral("Couldn't reach that server. Check the address and your network.") : s->problem;
            else if (!s->makePath({}))
                why = QStringLiteral("Zapframe isn't allowed to write there.");
            else
                out = s;
        }
    } else if (address.isEmpty() || !QDir().mkpath(address)) {
        why = QStringLiteral("That folder can't be used.");
    } else {
        out = std::make_shared<LocalStorage>(address);
    }
    if (problem)
        *problem = why;
    return out;
}

bool Storage::writeAll(const QString &path, const QByteArray &data)
{
    const auto f = open(path, Write);
    return f && f->write(0, data.constData(), data.size());
}

QString Storage::networkAddress(const QString &typed)
{
    QString s = typed.trimmed().replace(u'\\', u'/');
    if (s.startsWith(u"smb:", Qt::CaseInsensitive))
        s = s.mid(4);
    if (!s.startsWith(u"//"))
        return {};
    while (s.endsWith(u'/'))
        s.chop(1);
    const QStringList parts = s.mid(2).split(u'/', Qt::SkipEmptyParts);
    return parts.size() < 2 ? QString() : u"smb://" + parts.join(u'/');
}

QString Storage::safeName(const QString &name)
{
    QString out;
    for (const QChar c : name)
        out += c < u' ' || QStringView(u"/\\|").contains(c) ? QChar(u' ') : c == u':' ? QChar(u'-') : QStringView(u"<>\"?*").contains(c) ? QChar() : c;
    out.remove(QChar());
    out = out.simplified().left(120);
    while (out.endsWith(u'.') || out.endsWith(u' ')) // Windows drops these
        out.chop(1);
    while (out.startsWith(u'.')) // and this would hide it
        out.remove(0, 1);
    return out.isEmpty() ? QStringLiteral("Untitled") : out;
}
