#include "player.h"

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

    m_retryTimer.setSingleShot(true);
    m_retryTimer.callOnTimeout(this, &Player::load);
    m_watchdog.callOnTimeout(this, &Player::watchdog);
    m_watchdog.setInterval(1000);
}

Player::~Player()
{
    mpv_set_wakeup_callback(m_mpv.get(), nullptr, nullptr);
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
    m_attempt = 0;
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
    m_position = -1;
    m_playingSince.invalidate();
    m_lastProgress.start();
    m_lastTick = 0;
    m_watchdog.start();
    setState(m_attempt ? Reconnecting : Loading);

    // After two plain retries, every other attempt tries the other container format.
    const bool other = m_attempt >= 3 && m_attempt % 2 && !m_alternate.isEmpty();
    const QByteArray url = (other ? m_alternate : m_url).toEncoded();
    const char *command[] = {"loadfile", url.constData(), "replace", nullptr};
    mpv_node result{};
    m_entry = -1;
    if (mpv_command_ret(m_mpv.get(), command, &result) >= 0) {
        m_entry = toVariant(result).toMap().value("playlist_entry_id", -1).toLongLong();
        mpv_free_node_contents(&result);
    } else {
        streamLost();
    }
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
                && (end->reason == MPV_END_FILE_REASON_EOF || end->reason == MPV_END_FILE_REASON_ERROR))
                streamLost();
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *p = static_cast<mpv_event_property *>(e->data);
            if (e->reply_userdata == TimePos && p->format == MPV_FORMAT_DOUBLE) {
                const double t = *static_cast<double *>(p->data);
                const bool moved = m_position >= 0 && t != m_position;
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
