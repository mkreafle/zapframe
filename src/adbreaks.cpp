#include "adbreaks.h"
#include <QScopeGuard>
#include <QtMath>
#include <memory>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/pixdesc.h>
}

namespace AdBreaks {

Breaks find(const QList<double> &gaps, double length)
{
    // The beginning and the end of the recording may lie within a break.
    QList<double> at{0};
    for (const double g : gaps)
        if (g - at.last() > 1 && length - g > 1)
            at << g;
    at << length;
    const auto spot = [&](qsizetype i) { // from gap i to the next one
        const double d = at[i + 1] - at[i];
        if (i == 0 || i == at.size() - 2)
            return d < 31; // cut off, so any length
        return d > 4 && d < 125 && qAbs(d - 5 * qRound(d / 5)) < 1.2;
    };
    Breaks out;
    for (qsizetype i = 0; i < at.size() - 1;) {
        if (!spot(i)) {
            ++i;
            continue;
        }
        qsizetype to = i + 1;
        int whole = i > 0; // spots with both ends
        while (to < at.size() - 1 && spot(to))
            whole += ++to < at.size();
        const double long_ = at[to] - at[i];
        const bool edge = i == 0 || to == at.size() - 1;
        if (whole >= (edge ? 1 : 2) && long_ >= (edge ? 25 : 55) && long_ <= 600)
            out << qMakePair(at[i], at[to]);
        i = to;
    }
    // One odd piece in between, such as a trailer for the next show, doesn't end a break.
    for (qsizetype i = 0; i + 1 < out.size();) {
        if (out[i + 1].first - out[i].second < 65 && out[i + 1].second - out[i].first <= 600) {
            out[i].second = out[i + 1].second;
            out.removeAt(i + 1);
        } else {
            ++i;
        }
    }
    return out;
}

namespace {
struct Input {
    StorageFile *file;
    const std::atomic_bool *stop;
    qint64 at = 0;
};
struct Decoder {
    AVCodecContext *c = nullptr;
    int stream = -1;
    ~Decoder() { avcodec_free_context(&c); }
    bool open(AVFormatContext *f, AVMediaType type)
    {
        const AVCodec *codec = nullptr;
        stream = av_find_best_stream(f, type, -1, -1, &codec, 0);
        if (stream < 0 || !codec || !(c = avcodec_alloc_context3(codec)))
            return false;
        avcodec_parameters_to_context(c, f->streams[stream]->codecpar);
        c->thread_count = 1; // other things matter more
        c->pkt_timebase = f->streams[stream]->time_base;
        if (type == AVMEDIA_TYPE_VIDEO) { // only the brightness counts, so take every shortcut
            c->lowres = qMin<int>(codec->max_lowres, 3);
            c->skip_loop_filter = AVDISCARD_ALL;
            c->skip_frame = AVDISCARD_NONREF;
            c->flags2 |= AV_CODEC_FLAG2_FAST;
        }
        return avcodec_open2(c, codec, nullptr) == 0;
    }
};

bool isBlack(const AVFrame *f)
{
    const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(f->format));
    if (!d || !f->data[0] || (d->flags & AV_PIX_FMT_FLAG_RGB))
        return false;
    const int bytes = d->comp[0].depth > 8 ? 2 : 1, shift = d->comp[0].depth + d->comp[0].shift - 8;
    const int step = qMax(1, f->width / 180);
    qint64 sum = 0, n = 0, bright = 0;
    for (int y = f->height / 20; y < f->height - f->height / 20; y += step) { // some have a line of data at the top
        const uint8_t *line = f->data[0] + qint64(y) * f->linesize[0];
        for (int x = f->width / 20; x < f->width - f->width / 20; x += step, ++n) {
            const int v = bytes == 2 ? reinterpret_cast<const uint16_t *>(line)[x] >> shift : line[x];
            sum += v;
            bright += v > 48;
        }
    }
    const int black = f->color_range == AVCOL_RANGE_JPEG ? 8 : 24;
    return n && sum < n * black && bright * 500 < n;
}

bool isSilent(const AVFrame *f, int channels)
{
    double sum = 0;
    qint64 n = 0;
    const auto add = [&](auto sample, int planes, int each) {
        for (int p = 0; p < planes; ++p)
            for (int i = 0; i < f->nb_samples * each; i += 2, ++n) {
                const double v = sample(f->extended_data[p], i);
                sum += v * v;
            }
    };
    const bool planar = av_sample_fmt_is_planar(AVSampleFormat(f->format));
    const int planes = planar ? channels : 1, each = planar ? 1 : channels;
    switch (av_get_packed_sample_fmt(AVSampleFormat(f->format))) {
    case AV_SAMPLE_FMT_FLT: add([](const uint8_t *d, int i) { return double(reinterpret_cast<const float *>(d)[i]); }, planes, each); break;
    case AV_SAMPLE_FMT_S16: add([](const uint8_t *d, int i) { return reinterpret_cast<const int16_t *>(d)[i] / 32768.0; }, planes, each); break;
    case AV_SAMPLE_FMT_S32: add([](const uint8_t *d, int i) { return reinterpret_cast<const int32_t *>(d)[i] / 2147483648.0; }, planes, each); break;
    default: return false;
    }
    return n && sum / n < 1e-5; // -50 dB
}

// Times that go on evenly, whatever the stream does where it was interrupted.
struct Clock {
    double last = -1, shift = 0;
    double operator()(double t)
    {
        t += shift;
        if (last >= 0 && (t < last - 2 || t > last + 10)) {
            shift += last - t;
            t = last;
        }
        return last = qMax(last, t);
    }
};
}

Result scan(StorageFile &file, const std::atomic_bool &stop)
{
    av_log_set_level(AV_LOG_FATAL); // broadcasts always begin in the middle of something
    Result out;
    Input in{&file, &stop};
    constexpr int kBuffer = 1 << 18;
    auto *io = avio_alloc_context(static_cast<uint8_t *>(av_malloc(kBuffer)), kBuffer, 0, &in,
        [](void *p, uint8_t *to, int most) -> int {
            auto *in = static_cast<Input *>(p);
            const qint64 n = *in->stop ? -1 : in->file->read(in->at, reinterpret_cast<char *>(to), most);
            if (n > 0)
                in->at += n;
            return n > 0 ? int(n) : n == 0 ? AVERROR_EOF : AVERROR(EIO);
        }, nullptr,
        [](void *p, int64_t to, int whence) -> int64_t {
            auto *in = static_cast<Input *>(p);
            if (whence & AVSEEK_SIZE)
                return in->file->size();
            return in->at = to; // only ever absolute
        });
    AVFormatContext *f = avformat_alloc_context();
    f->pb = io;
    const auto tidy = qScopeGuard([&] {
        avformat_close_input(&f);
        av_freep(&io->buffer);
        avio_context_free(&io);
    });
    if (avformat_open_input(&f, nullptr, av_find_input_format("mpegts"), nullptr) < 0) // frees f if it fails
        return out;
    if (avformat_find_stream_info(f, nullptr) < 0)
        return out;
    Decoder video, audio;
    if (!video.open(f, AVMEDIA_TYPE_VIDEO))
        return out;
    const bool sound = audio.open(f, AVMEDIA_TYPE_AUDIO);
    out.rate = av_q2d(f->streams[video.stream]->avg_frame_rate);
    for (unsigned i = 0; i < f->nb_streams; ++i)
        if (int(i) != video.stream && int(i) != audio.stream)
            f->streams[i]->discard = AVDISCARD_ALL;

    using Spans = QList<QPair<double, double>>;
    Spans black, silent;
    const auto note = [](Spans &s, double from, double to, double join) {
        if (!s.isEmpty() && from - s.last().second < join)
            s.last().second = qMax(s.last().second, to);
        else
            s << qMakePair(from, to);
    };
    // Both streams have to be on one clock, or their gaps wouldn't meet.
    Clock clock;
    double first = -1, offset = 0;
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> p(av_packet_alloc(), [](AVPacket *x) { av_packet_free(&x); });
    std::unique_ptr<AVFrame, void (*)(AVFrame *)> frame(av_frame_alloc(), [](AVFrame *x) { av_frame_free(&x); });
    bool pictures = false;
    int rc;
    while ((rc = av_read_frame(f, p.get())) >= 0 && !stop) {
        Decoder &d = p->stream_index == video.stream ? video : audio;
        if (p->stream_index == video.stream && p->dts != AV_NOPTS_VALUE) {
            const double t = p->dts * av_q2d(d.c->pkt_timebase);
            const double even = clock(t);
            if (first < 0)
                first = even;
            offset = even - t - first;
            out.length = even - first;
        }
        if ((p->stream_index == video.stream || (sound && p->stream_index == audio.stream)) && avcodec_send_packet(d.c, p.get()) >= 0) {
            while (avcodec_receive_frame(d.c, frame.get()) >= 0) {
                if (frame->best_effort_timestamp == AV_NOPTS_VALUE || first < 0)
                    continue;
                const double t = frame->best_effort_timestamp * av_q2d(d.c->pkt_timebase) + offset;
                if (&d == &video) {
                    pictures = true;
                    if (isBlack(frame.get()))
                        note(black, t, t + 0.04, 0.15);
                } else if (isSilent(frame.get(), d.c->ch_layout.nb_channels)) {
                    note(silent, t, t + double(frame->nb_samples) / qMax(1, d.c->sample_rate), 0.08);
                }
            }
        }
        av_packet_unref(p.get());
    }
    if (stop || !pictures || rc != AVERROR_EOF)
        return out;
    qsizetype s = 0;
    for (const auto &b : std::as_const(black)) {
        while (s < silent.size() && silent[s].second < b.first - 0.3)
            ++s;
        if (!sound || (s < silent.size() && silent[s].first < b.second + 0.3))
            out.gaps << qMax(0.0, (b.first + b.second) / 2);
    }
    out.breaks = find(out.gaps, out.length);
    out.ok = true;
    return out;
}

QByteArray edl(const Result &r)
{
    QByteArray out;
    for (const auto &[from, to] : r.breaks)
        out += QByteArray::number(from, 'f', 2) + '\t' + QByteArray::number(to, 'f', 2) + "\t3\n";
    return out;
}

QByteArray frames(const Result &r)
{
    const double rate = r.rate > 0 ? r.rate : 25;
    QByteArray out = "FILE PROCESSING COMPLETE " + QByteArray::number(qint64(r.length * rate)).rightJustified(6) + " FRAMES AT " + QByteArray::number(qRound(rate * 100)).rightJustified(5) + "\n-------------------\n";
    for (const auto &[from, to] : r.breaks)
        out += QByteArray::number(qint64(from * rate)) + '\t' + QByteArray::number(qint64(to * rate)) + '\n';
    return out;
}
}
