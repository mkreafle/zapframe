#include "adbreaks.h"
#include <QScopeGuard>
#include <QtMath>
#include <algorithm>
#include <vector>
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

Breaks withoutLogo(const QList<float> &seen, double every, const QList<double> &gaps, double length)
{
    // Single pictures can deceive, so the majority of the ones around counts.
    QList<bool> there;
    for (qsizetype i = 0; i < seen.size(); ++i) {
        int yes = 0, all = 0;
        for (qsizetype j = qMax<qsizetype>(0, i - 2); j <= qMin(seen.size() - 1, i + 2); ++j, ++all)
            yes += seen[j] > 0.5f;
        there << (yes * 2 > all);
    }
    Breaks out;
    for (qsizetype i = 0; i < there.size(); ++i) {
        if (there[i])
            continue;
        const qsizetype from = i;
        while (i < there.size() && !there[i])
            ++i;
        out << qMakePair(from * every, qMin(length, i * every));
    }
    for (qsizetype i = 0; i + 1 < out.size();) { // a glimpse in between, such as a promotion with the logo
        if (out[i + 1].first - out[i].second < 20 && out[i + 1].second - out[i].first < 600) {
            out[i].second = out[i + 1].second;
            out.removeAt(i + 1);
        } else {
            ++i;
        }
    }
    out.removeIf([&](const auto &b) {
        const bool edge = b.first < every * 2 || b.second > length - every * 2;
        return b.second - b.first < (edge ? 30 : 60) || b.second - b.first > 600; // shorter ones are full-screen graphics
    });
    // The logo often goes early and comes back late. Better to miss a spot than to cut into the programme.
    const auto nearest = [&](double t, double before, double after) {
        double best = t;
        double far = 1e9;
        for (const double g : gaps)
            if (g > t - before && g < t + after && qAbs(g - t) < far) {
                far = qAbs(g - t);
                best = g;
            }
        return best;
    };
    for (auto &b : out) {
        if (b.first > every)
            b.first = nearest(b.first, 4, 40);
        if (b.second < length - every)
            b.second = nearest(b.second, 25, 4);
    }
    // A change of studio also takes banners away, but not through a black and silent moment.
    out.removeIf([&](const auto &b) { return std::none_of(gaps.begin(), gaps.end(), [&](double g) { return g > b.first - 6 && g < b.second + 6; }); });
    return out;
}

Breaks combine(const Breaks &bare, const Breaks &spots)
{
    Breaks all = bare + spots;
    std::sort(all.begin(), all.end());
    Breaks out;
    for (const auto &b : std::as_const(all)) {
        if (!out.isEmpty() && b.first <= out.last().second + 1)
            out.last().second = qMax(out.last().second, b.second);
        else
            out << b;
    }
    return out;
}

namespace {
// Remembers where the edges are in a picture every now and then. What stays in the same place most of the time,
// but not always, is the logo or another banner of the channel.
class Edges
{
public:
    static constexpr double kEvery = 2;
    void add(const AVFrame *f, double t)
    {
        if (t < double(m_all.size()) * kEvery)
            return;
        const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(AVPixelFormat(f->format));
        if (!d || !f->data[0] || (d->flags & AV_PIX_FMT_FLAG_RGB))
            return;
        const bool wide = d->comp[0].depth > 8;
        const int shift = wide ? d->comp[0].depth + d->comp[0].shift - 8 : 0;
        std::vector<uint8_t> small(kW * kH);
        for (int y = 0; y < kH; ++y)
            for (int x = 0; x < kW; ++x) {
                int sum = 0, n = 0;
                const int y1 = qMax((y + 1) * f->height / kH, y * f->height / kH + 1), x1 = qMax((x + 1) * f->width / kW, x * f->width / kW + 1);
                for (int v = y * f->height / kH; v < y1; ++v)
                    for (int u = x * f->width / kW; u < x1; ++u, ++n)
                        sum += wide ? reinterpret_cast<const uint16_t *>(f->data[0] + qint64(v) * f->linesize[0])[u] >> shift : f->data[0][qint64(v) * f->linesize[0] + u];
                small[y * kW + x] = uint8_t(sum / n);
            }
        std::vector<bool> edge(kW * kH);
        for (int y = 5; y < kH - 5; ++y) // nobody puts a logo right at the border
            for (int x = 8; x < kW - 8; ++x) {
                if (x > kW / 4 && x < kW * 3 / 4 && y > kH / 4 && y < kH * 2 / 3)
                    continue; // that is where the programme is
                const int i = y * kW + x;
                edge[i] = qAbs(small[i + 1] - small[i - 1]) + qAbs(small[i + kW] - small[i - kW]) > 28;
            }
        while (double(m_all.size()) * kEvery <= t) // also over a hole in the recording
            m_all.push_back(edge);
    }
    QList<float> seen() const // empty if there is no logo to be sure of
    {
        const int n = int(m_all.size());
        if (n * kEvery < 480)
            return {};
        std::vector<int> count(kW * kH);
        for (const auto &e : m_all)
            for (int i = 0; i < kW * kH; ++i)
                count[i] += e[i];
        // In a programme with a lot of commercials the logo is still there for more than 35% of the time.
        std::vector<int> mask;
        for (int i = 0; i < kW * kH; ++i)
            if (count[i] > n * 0.35 && count[i] < n * 0.95)
                mask.push_back(i);
        withoutBars(mask);
        // Other edges are in there too, such as the border of the picture. Keep the ones that come and go together.
        std::vector<float> part(n);
        float low = 0, high = 0;
        for (int round = 0; round < 4; ++round) {
            if (mask.size() < 15)
                return {};
            for (int k = 0; k < n; ++k) {
                int hit = 0;
                for (const int i : mask)
                    hit += m_all[k][i];
                part[k] = float(hit) / float(mask.size());
            }
            const auto [least, most] = std::minmax_element(part.begin(), part.end());
            low = *least;
            high = *most;
            int with = 0;
            for (int turn = 0; turn < 12; ++turn) { // the middles of the two groups
                float a = 0, b = 0;
                with = 0;
                for (const float x : part)
                    x > (low + high) / 2 ? (++with, b += x) : a += x;
                if (!with || with == n)
                    return {};
                low = a / float(n - with);
                high = b / float(with);
            }
            if (round == 3 || with < n * 0.35)
                break;
            std::vector<int> better;
            for (int i = 0; i < kW * kH; ++i) {
                if (count[i] < n * 0.3 || count[i] > n * 0.97)
                    continue;
                int in = 0, out = 0;
                for (int k = 0; k < n; ++k)
                    if (m_all[k][i])
                        ++(part[k] > (low + high) / 2 ? in : out);
                if (float(in) / float(with) - float(out) / float(n - with) > 0.5f)
                    better.push_back(i);
            }
            mask = std::move(better);
            withoutBars(mask);
        }
        if (high - low < 0.5f)
            return {};
        QList<float> out;
        for (const float x : part)
            out << (x - low) / (high - low);
        return out;
    }

private:
    static constexpr int kW = 320, kH = 180;
    // A line across the whole picture is where a black bar begins. It vanishes whenever the picture is dark there.
    static void withoutBars(std::vector<int> &mask)
    {
        std::vector<int> row(kH), column(kW);
        for (const int i : mask) {
            ++row[i / kW];
            ++column[i % kW];
        }
        std::erase_if(mask, [&](int i) { return row[i / kW] > kW * 0.6 || column[i % kW] > kH * 0.6; });
    }
    std::vector<std::vector<bool>> m_all;
};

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
            c->lowres = qMin<int>(codec->max_lowres, c->width > 1000 ? 2 : c->width > 500 ? 1 : 0);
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
    if (avformat_open_input(&f, nullptr, nullptr, nullptr) < 0) // frees f if it fails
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
    // A converted recording keeps the times of the broadcast's beginning, also if its first picture comes later.
    double first = qstrcmp(f->iformat->name, "mpegts") ? 0 : -1, offset = 0;
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> p(av_packet_alloc(), [](AVPacket *x) { av_packet_free(&x); });
    std::unique_ptr<AVFrame, void (*)(AVFrame *)> frame(av_frame_alloc(), [](AVFrame *x) { av_frame_free(&x); });
    bool pictures = false;
    Edges edges;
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
                    edges.add(frame.get(), t);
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
    const QList<float> logo = edges.seen();
    out.logo = !logo.isEmpty();
    out.bare = withoutLogo(logo, Edges::kEvery, out.gaps, out.length);
    out.breaks = combine(out.bare, find(out.gaps, out.length));
    double all = 0;
    for (const auto &[from, to] : std::as_const(out.breaks))
        all += to - from;
    if (all > out.length * 0.9) // that is no commercial but the whole recording
        out.breaks.clear();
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
