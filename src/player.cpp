#include "player.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QGuiApplication>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>
#include <QtMath>
#include <unistd.h>
#include <utility>
#include <mpv/client.h>
#include <mpv/render_gl.h>
#include <mpv/stream_cb.h>
#include <QFile>

namespace {
// The Steam Frame's video decoder. The sandbox hides it unless the user has allowed access to devices.
bool hasFrameDecoder()
{
    static const bool found = access("/dev/video-dec0", R_OK | W_OK) == 0;
    return found;
}

// mpv never picks this kind of decoder by itself, so it has to be named.
const char *hardwareDecoders()
{
    return hasFrameDecoder() ? "v4l2m2m-copy,auto-safe" : "auto-safe";
}

constexpr int kMaxAttempts = 8;
constexpr qint64 kStallMs = 20000;  // no picture movement for this long means the stream is dead
constexpr qint64 kFirstWaitMs = 40000; // some servers only start encoding when a channel is opened
constexpr qint64 kStableMs = 15000; // playing this long resets the retry count

class VideoRenderer : public QQuickFramebufferObject::Renderer
{
public:
    VideoRenderer(std::shared_ptr<mpv_handle> mpv, Player *item) : m_mpv(std::move(mpv)), m_item(item) {}
    ~VideoRenderer() override
    {
        if (m_context)
            mpv_render_context_free(m_context); // must happen before mpv itself goes away
    }

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        if (!m_context) {
            mpv_opengl_init_params gl{[](void *, const char *name) -> void * {
                auto *c = QOpenGLContext::currentContext();
                return c ? reinterpret_cast<void *>(c->getProcAddress(name)) : nullptr;
            }, nullptr};
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                {MPV_RENDER_PARAM_INVALID, nullptr},
                {MPV_RENDER_PARAM_INVALID, nullptr}};
            // Hardware decoding needs the native display to share frames with the GPU.
            if (auto *x = qGuiApp->nativeInterface<QNativeInterface::QX11Application>())
                params[2] = {MPV_RENDER_PARAM_X11_DISPLAY, x->display()};
#if QT_CONFIG(wayland)
            else if (auto *w = qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>())
                params[2] = {MPV_RENDER_PARAM_WL_DISPLAY, w->display()};
#endif
            if (const int rc = mpv_render_context_create(&m_context, m_mpv.get(), params); rc < 0) {
                qWarning("Could not start video output: %s", mpv_error_string(rc));
                m_context = nullptr;
            } else {
                mpv_render_context_set_update_callback(m_context, [](void *item) {
                    QMetaObject::invokeMethod(static_cast<Player *>(item), &QQuickItem::update, Qt::QueuedConnection);
                }, m_item);
            }
        }
        return new QOpenGLFramebufferObject(size);
    }

    void render() override
    {
        if (!m_context)
            return;
        QQuickOpenGLUtils::resetOpenGLState();
        auto *fbo = framebufferObject();
        mpv_opengl_fbo target{int(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flip = 0, block = 0;
        mpv_render_param params[] = {{MPV_RENDER_PARAM_OPENGL_FBO, &target},
                                     {MPV_RENDER_PARAM_FLIP_Y, &flip},
                                     {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &block},
                                     {MPV_RENDER_PARAM_INVALID, nullptr}};
        mpv_render_context_render(m_context, params);
        QQuickOpenGLUtils::resetOpenGLState();
    }

private:
    std::shared_ptr<mpv_handle> m_mpv;
    Player *m_item;
    mpv_render_context *m_context = nullptr;
};

QVariant toVariant(const mpv_node &n)
{
    switch (n.format) {
    case MPV_FORMAT_STRING: return QString::fromUtf8(n.u.string);
    case MPV_FORMAT_FLAG: return bool(n.u.flag);
    case MPV_FORMAT_INT64: return qint64(n.u.int64);
    case MPV_FORMAT_DOUBLE: return n.u.double_;
    case MPV_FORMAT_NODE_ARRAY: {
        QVariantList l;
        for (int i = 0; i < n.u.list->num; ++i)
            l << toVariant(n.u.list->values[i]);
        return l;
    }
    case MPV_FORMAT_NODE_MAP: {
        QVariantMap m;
        for (int i = 0; i < n.u.list->num; ++i)
            m.insert(QString::fromUtf8(n.u.list->keys[i]), toVariant(n.u.list->values[i]));
        return m;
    }
    default: return {};
    }
}

QVariant mpvProperty(mpv_handle *mpv, const char *name)
{
    mpv_node node;
    if (mpv_get_property(mpv, name, MPV_FORMAT_NODE, &node) < 0)
        return {};
    const QVariant v = toVariant(node);
    mpv_free_node_contents(&node);
    return v;
}

constexpr qint64 kLiveMs = 8000; // closer to the newest part than this counts as live

// Half a gigabyte, or less on a small machine: about 10 to 25 minutes of HD.
qint64 tapeMemory()
{
    const qint64 all = qint64(sysconf(_SC_PHYS_PAGES)) * sysconf(_SC_PAGESIZE);
    return qBound(qint64(64) << 20, all / 16, qint64(512) << 20);
}

// What mpv sees of the tape: from one place to the next interruption, or on and on.
struct Reader {
    std::shared_ptr<Tape> tape;
    qint64 start, at;
    QByteArray head; // programme tables, so that the picture comes at once
    std::atomic_bool stop = false;
};

enum Observed : uint64_t { TimePos = 1, CachePaused, Tracks };
}

Player::Player(QQuickItem *parent)
    : QQuickFramebufferObject(parent), m_mpv(mpv_create(), [](mpv_handle *h) { if (h) mpv_terminate_destroy(h); })
{
    if (!m_mpv)
        qFatal("Could not create the video player");
    mpv_handle *h = m_mpv.get();
    const std::pair<const char *, const char *> options[] = {
        {"config", "no"}, {"vo", "libmpv"}, {"idle", "yes"}, {"input-default-bindings", "no"},
        {"osd-level", "0"}, {"load-scripts", "no"},
        {"user-agent", "Zapper/" APP_VERSION}, {"network-timeout", "45"}, // the watchdog is quicker
        // Streams with unknown data tracks are otherwise studied for many seconds before they start.
        // The Frame's decoder fails if the picture size isn't known when it opens, so it gets longer.
        {"demuxer-lavf-analyzeduration", hasFrameDecoder() ? "5" : "1"},
        {"cache", "yes"}, {"demuxer-max-bytes", "64MiB"}, {"demuxer-max-back-bytes", "8MiB"},
        // Start after a short buffer; Wi-Fi hiccups on a handheld are then invisible.
        {"cache-pause-initial", "yes"}, {"cache-pause-wait", "1"},
        {"deinterlace", "auto"}, {"sid", "no"}, {"sub-create-cc-track", "yes"},
        {"audio-client-name", "Zapper"}, {"hwdec", hardwareDecoders()},
    };
    for (const auto &[name, value] : options)
        if (const int rc = mpv_set_option_string(h, name, value); rc < 0)
            qWarning("mpv option %s: %s", name, mpv_error_string(rc));
    mpv_request_log_messages(h, qEnvironmentVariableIsSet("ZAPPER_DEBUG") ? "v" : "no");
    if (mpv_initialize(h) < 0)
        qFatal("Could not start the video player");
    mpv_observe_property(h, TimePos, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(h, CachePaused, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(h, Tracks, "track-list", MPV_FORMAT_NONE);
    mpv_observe_property(h, Tracks, "hwdec-current", MPV_FORMAT_NONE);
    mpv_observe_property(h, Tracks, "video-params", MPV_FORMAT_NONE);
    mpv_set_wakeup_callback(h, [](void *self) {
        QMetaObject::invokeMethod(static_cast<Player *>(self), &Player::drainEvents, Qt::QueuedConnection);
    }, this);

    mpv_stream_cb_add_ro(h, "zapper", m_shared.get(), [](void *shared, char *uri, mpv_stream_cb_info *info) -> int {
        auto *s = static_cast<Shared *>(shared);
        QMutexLocker l(&s->lock);
        if (!s->tape)
            return MPV_ERROR_LOADING_FAILED;
        const qint64 at = QByteArray(uri).mid(9).toLongLong();
        auto *r = new Reader{s->tape, at, at, s->tape->tables(at)};
        info->cookie = r;
        info->read_fn = [](void *c, char *to, uint64_t most) -> int64_t {
            auto *r = static_cast<Reader *>(c);
            if (!r->head.isEmpty()) {
                const qint64 n = qMin<qint64>(most, r->head.size());
                memcpy(to, r->head.constData(), n);
                r->head.remove(0, n);
                return n;
            }
            const qint64 n = r->tape->read(r->at, to, most, r->start, r->stop);
            if (n > 0)
                r->at += n;
            return n;
        };
        info->cancel_fn = [](void *c) { auto *r = static_cast<Reader *>(c); r->stop = true; r->tape->wake(); };
        info->close_fn = [](void *c) { delete static_cast<Reader *>(c); };
        return 0;
    });
    connect(&m_feed, &Feed::lost, this, &Player::feedLost);
    connect(&m_feed, &Feed::unsuitable, this, [this] {
        m_direct = true;
        load();
    });
    m_feedRetry.setSingleShot(true);
    m_feedRetry.callOnTimeout(this, &Player::startFeed);
    m_jumpTimer.setSingleShot(true);
    m_jumpTimer.setInterval(250);
    m_jumpTimer.callOnTimeout(this, [this] {
        if (m_goal >= 0 && m_tape)
            openAt(m_tape->startAt(m_goal), false);
    });

    m_retryTimer.setSingleShot(true);
    m_retryTimer.callOnTimeout(this, &Player::load);
    m_watchdog.callOnTimeout(this, &Player::watchdog);
    m_watchdog.setInterval(1000);
}

Player::~Player()
{
    mpv_set_wakeup_callback(m_mpv.get(), nullptr, nullptr);
    m_feed.stop();
    if (m_tape)
        m_tape->close(); // lets go of a waiting reader
}

QQuickFramebufferObject::Renderer *Player::createRenderer() const
{
    window()->setPersistentSceneGraph(true);
    return new VideoRenderer(m_mpv, const_cast<Player *>(this));
}

void Player::setState(State state)
{
    if (m_state == state)
        return;
    m_state = state;
    emit stateChanged();
}

void Player::play(const QUrl &url, const QUrl &alternate, const QString &userAgent, const QString &referrer)
{
    mpv_set_property_string(m_mpv.get(), "user-agent", userAgent.isEmpty() ? "Zapper/" APP_VERSION : userAgent.toUtf8().constData());
    mpv_set_property_string(m_mpv.get(), "referrer", referrer.toUtf8().constData());
    m_url = url;
    m_alternate = alternate;
    m_userAgent = userAgent.isEmpty() ? "Zapper/" APP_VERSION : userAgent.toUtf8();
    m_referrer = referrer.toUtf8();
    m_attempt = 0;
    m_direct = !Feed::handles(url);
    m_feed.stop();
    if (m_tape)
        m_tape->close();
    m_tape.reset();
    if (m_paused)
        setPaused(false);
    load();
}

void Player::retry()
{
    if (!m_url.isEmpty()) {
        m_attempt = 0;
        load();
    }
}

void Player::load()
{
    m_retryTimer.stop();
    if (m_away) {
        m_resume = true;
        return;
    }
    m_playingSince.invalidate();
    m_lastTick = 0;
    m_watchdog.start();
    setState(m_attempt ? Reconnecting : Loading);
    if (!m_direct) {
        startFeed();
        return openAt(m_tape->end(), true);
    }
    m_feed.stop();
    m_atLive = true;
    m_goal = -1;
    emit placeChanged();
    // After two plain retries, every other attempt tries the other container format.
    const bool other = m_attempt >= 3 && m_attempt % 2 && !m_alternate.isEmpty();
    if (!command((other ? m_alternate : m_url).toEncoded()))
        streamLost();
}

bool Player::command(const QByteArray &address, const QByteArray &options)
{
    m_position = -1;
    m_lastProgress.start();
    m_entry = -1;
    const char *command[] = {"loadfile", address.constData(), "replace", "-1", options.isEmpty() ? nullptr : options.constData(), nullptr};
    mpv_node result{};
    if (mpv_command_ret(m_mpv.get(), command, &result) < 0)
        return false;
    m_entry = toVariant(result).toMap().value("playlist_entry_id", -1).toLongLong();
    mpv_free_node_contents(&result);
    return true;
}

// Fetches the channel again, after what is already on the tape.
void Player::startFeed()
{
    m_feedRetry.stop();
    if (m_url.isEmpty() || m_direct)
        return;
    if (!m_tape) {
        std::function<std::shared_ptr<Storage>()> open;
        QString folder;
        if (!m_placeAddress.isEmpty()) {
            open = [a = m_placeAddress, u = m_placeUser, p = m_placePassword] { return Storage::open(a, u, p); };
            // Several devices may share a place, and each cleans up only after itself.
            QFile id("/etc/machine-id");
            folder = QStringLiteral(".zapper-live-") + (id.open(QIODevice::ReadOnly) ? QString::fromLatin1(QCryptographicHash::hash(id.readAll(), QCryptographicHash::Sha256).toHex().left(8)) : QStringLiteral("0"));
        }
        m_tape = std::make_shared<Tape>(tapeMemory(), open, folder, m_placeMost);
        QMutexLocker l(&m_shared->lock);
        m_shared->tape = m_tape;
    }
    m_tape->cut();
    const int misses = qMax(m_attempt, m_feedMisses);
    const bool other = misses >= 3 && misses % 2 && !m_alternate.isEmpty();
    m_feed.start(m_tape, other ? m_alternate : m_url, m_userAgent, m_referrer);
}

// Somebody who is watching an earlier part, or has paused, needn't notice.
void Player::feedLost()
{
    if (m_url.isEmpty() || m_direct)
        return;
    if (m_atLive && !m_paused)
        return streamLost();
    m_feedRetry.start(qMin(1000 << qMin(m_feedMisses++, 5), 30000));
}

void Player::openAt(qint64 offset, bool live)
{
    m_jumpTimer.stop();
    m_opened = offset;
    m_base = m_tape->timeAt(offset);
    m_played = 0;
    m_goal = -1;
    m_atLive = live;
    if (!command("zapper://" + QByteArray::number(offset), "demuxer-lavf-format=mpegts"))
        streamLost();
    emit placeChanged();
}

qint64 Player::place() const
{
    if (m_goal >= 0)
        return m_goal;
    if (!m_tape)
        return 0;
    // At the start nothing had arrived yet.
    const qint64 base = m_base && m_tape->timeAt(m_opened) <= m_base ? m_base : m_tape->timeAt(m_opened);
    return qBound(m_tape->beginTime(), base + qint64(m_played * 1000), m_tape->endTime());
}

double Player::position() const { return place() / 1000.0; }

void Player::setPaused(bool paused)
{
    if (paused == m_paused || (paused && (!rewindable() || !wanted())))
        return;
    const qint64 was = place();
    m_paused = paused;
    int flag = paused;
    mpv_set_property(m_mpv.get(), "pause", MPV_FORMAT_FLAG, &flag);
    m_lastProgress.start();
    if (paused)
        m_atLive = false;
    else if (m_tape && was <= m_tape->beginTime() && m_tape->begin() > m_opened) // paused for longer than the tape
        openAt(m_tape->startAt(m_tape->beginTime() + 1000), false);
    emit placeChanged();
}

void Player::jump(double seconds)
{
    if (!rewindable() || !wanted())
        return;
    const qint64 to = place() + qint64(seconds * 1000);
    if (seconds > 0 && to > m_tape->endTime() - kLiveMs)
        return goLive();
    m_goal = qMax(m_tape->beginTime(), to);
    m_atLive = false;
    m_jumpTimer.start(); // several in a row become one
    emit placeChanged();
}

void Player::goLive()
{
    if (!rewindable() || !wanted() || live())
        return;
    if (m_paused)
        setPaused(false);
    if (m_feedRetry.isActive())
        return retry();
    openAt(qMax(m_tape->startAt(m_tape->endTime() - 1500), m_tape->begin()), true);
}

void Player::setTapePlace(const QString &address, const QString &user, const QString &password, double most)
{
    m_placeAddress = address;
    m_placeUser = user;
    m_placePassword = password;
    m_placeMost = qint64(most); // from the next channel on
}

void Player::setAway(bool away)
{
    if (m_away == away)
        return;
    m_away = away;
    if (away && wanted()) {
        m_resume = true;
        halt();
    } else if (!away && std::exchange(m_resume, false)) {
        retry();
    }
    emit awayChanged();
}

void Player::stop()
{
    m_url.clear();
    m_resume = false;
    halt();
}

void Player::halt()
{
    m_retryTimer.stop();
    m_watchdog.stop();
    m_feedRetry.stop();
    m_jumpTimer.stop();
    m_feed.stop();
    if (m_tape)
        m_tape->close();
    m_tape.reset();
    {
        QMutexLocker l(&m_shared->lock);
        m_shared->tape.reset();
    }
    m_goal = -1;
    if (m_paused)
        setPaused(false);
    emit placeChanged();
    m_entry = -1;
    const char *command[] = {"stop", nullptr};
    mpv_command_async(m_mpv.get(), 0, command);
    setState(Stopped);
}

void Player::streamLost()
{
    if (m_url.isEmpty() || m_retryTimer.isActive())
        return;
    m_entry = -1;
    m_watchdog.stop();
    m_feed.stop();
    if (++m_attempt > kMaxAttempts) {
        const char *command[] = {"stop", nullptr};
        mpv_command_async(m_mpv.get(), 0, command);
        return setState(Failed);
    }
    m_state = Reconnecting;
    emit stateChanged(); // the attempt number changed even if the state did not
    m_retryTimer.start(qMin(500 << (m_attempt - 1), 8000));
}

void Player::watchdog()
{
    // The one-second tick arriving much later by the wall clock means the system slept. The
    // connection is dead by then, so go straight back to live instead of waiting for a stall.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool slept = m_lastTick && now - m_lastTick > 10000;
    m_lastTick = now;
    if (slept)
        return retry();
    if (m_tape)
        emit placeChanged(); // the newest part moves on
    if (m_paused)
        return m_lastProgress.start(), void();
    if (m_playingSince.isValid() && m_state == Playing && m_playingSince.elapsed() > kStableMs)
        m_feedMisses = 0;
    if (m_playingSince.isValid() && m_state == Playing && m_playingSince.elapsed() > kStableMs)
        m_attempt = 0;
    const bool starting = m_attempt == 0 && !m_playingSince.isValid();
    if (m_lastProgress.elapsed() > (starting ? kFirstWaitMs : kStallMs))
        streamLost();
}

void Player::drainEvents()
{
    for (;;) {
        mpv_event *e = mpv_wait_event(m_mpv.get(), 0);
        if (e->event_id == MPV_EVENT_NONE)
            break;
        switch (e->event_id) {
        case MPV_EVENT_LOG_MESSAGE: {
            auto *m = static_cast<mpv_event_log_message *>(e->data);
            fprintf(stderr, "[mpv/%s] %s", m->prefix, m->text);
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *end = static_cast<mpv_event_end_file *>(e->data);
            // A live channel has no natural end, so EOF is a drop just like an error.
            if (end->playlist_entry_id == m_entry
                && (end->reason == MPV_END_FILE_REASON_EOF || end->reason == MPV_END_FILE_REASON_ERROR)) {
                // On the tape it is where the stream was interrupted, and it goes on after that.
                const qint64 next = m_tape && !m_direct ? m_tape->cutAfter(m_opened) : -1;
                if (next >= 0 && !m_retryTimer.isActive())
                    openAt(next, m_atLive);
                else if (m_tape && !m_direct && !m_atLive && m_tape->begin() > m_opened)
                    openAt(m_tape->startAt(m_tape->beginTime() + 1000), false); // the tape ran out under it
                else
                    streamLost();
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *p = static_cast<mpv_event_property *>(e->data);
            if (e->reply_userdata == TimePos && p->format == MPV_FORMAT_DOUBLE) {
                const double t = *static_cast<double *>(p->data);
                const bool moved = m_position >= 0 && t != m_position;
                if (moved && t > m_position && t - m_position < 3)
                    m_played += t - m_position;
                m_position = t;
                if (moved && m_entry >= 0) {
                    m_lastProgress.restart();
                    if (!m_playingSince.isValid())
                        m_playingSince.start();
                    setState(Playing);
                }
            } else if (e->reply_userdata == CachePaused && p->format == MPV_FORMAT_FLAG) {
                if (*static_cast<int *>(p->data) && m_state == Playing) {
                    m_playingSince.invalidate();
                    setState(Buffering);
                }
            } else if (e->reply_userdata == Tracks) {
                updateTracks();
            }
            break;
        }
        default: break;
        }
    }
}

void Player::updateTracks()
{
    m_audio.clear();
    m_subs.clear();
    for (const QVariant &v : mpvProperty(m_mpv.get(), "track-list").toList()) {
        const QVariantMap t = v.toMap();
        const QString type = t.value("type").toString();
        if (type != u"audio" && type != u"sub")
            continue;
        QVariantList &list = type == u"audio" ? m_audio : m_subs;
        QStringList label;
        if (const QString s = t.value("lang").toString(); !s.isEmpty())
            label << s.toUpper();
        if (const QString s = t.value("title").toString(); !s.isEmpty())
            label << s;
        if (label.isEmpty())
            label << QStringLiteral("Track %1").arg(list.size() + 1);
        if (const int n = t.value("demux-channel-count").toInt(); n > 0)
            label << (n == 1 ? QStringLiteral("mono") : n == 2 ? QStringLiteral("stereo") : QStringLiteral("%1 channels").arg(n));
        list << QVariantMap{{"id", t.value("id")}, {"label", label.join(u' ')}, {"selected", t.value("selected").toBool()}};
    }
    const QVariantMap video = mpvProperty(m_mpv.get(), "video-params").toMap();
    QStringList info;
    if (video.contains("w"))
        info << QStringLiteral("%1×%2").arg(video["w"].toInt()).arg(video["h"].toInt());
    if (const double fps = mpvProperty(m_mpv.get(), "container-fps").toDouble(); fps > 0)
        info << QStringLiteral("%1 fps").arg(qRound(fps * 100) / 100.0);
    if (const QString codec = mpvProperty(m_mpv.get(), "video-format").toString(); !codec.isEmpty())
        info << codec.toUpper();
    const QString hw = mpvProperty(m_mpv.get(), "hwdec-current").toString();
    if (!info.isEmpty())
        info << (hw.isEmpty() || hw == u"no" ? QStringLiteral("software decoding") : hw + QStringLiteral(" decoding"));
    m_info = info.join(QStringLiteral(" · "));
    emit tracksChanged();
}

void Player::selectTrack(const QString &type, int id)
{
    const QByteArray value = id > 0 ? QByteArray::number(id) : QByteArray("no");
    mpv_set_property_string(m_mpv.get(), type == u"audio" ? "aid" : "sid", value.constData());
}

void Player::setPictureMode(int mode)
{
    m_pictureMode = mode;
    mpv_set_property_string(m_mpv.get(), "panscan", mode == 1 ? "1.0" : "0.0");
    mpv_set_property_string(m_mpv.get(), "keepaspect", mode == 2 ? "no" : "yes");
    emit optionsChanged();
}

void Player::setHardwareDecoding(bool on)
{
    if (m_hardwareDecoding == on)
        return;
    m_hardwareDecoding = on;
    mpv_set_property_string(m_mpv.get(), "hwdec", on ? hardwareDecoders() : "no");
    emit optionsChanged();
}

void Player::setVolume(int percent)
{
    if (m_volume == percent)
        return;
    m_volume = percent;
    double volume = percent;
    mpv_set_property(m_mpv.get(), "volume", MPV_FORMAT_DOUBLE, &volume);
    emit optionsChanged();
}
