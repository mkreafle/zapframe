#include "convert.h"
#include <QHash>
#include <QScopeGuard>
#include <cmath>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace {
constexpr int kBuffer = 1 << 20;

struct File {
    StorageFile *file;
    const std::atomic_bool *stop = nullptr;
    qint64 at = 0, end = 0; // end: of what was written
};
int64_t seek(void *p, int64_t to, int whence)
{
    auto *f = static_cast<File *>(p);
    if (whence & AVSEEK_SIZE)
        return f->end ? f->end : f->file->size();
    return f->at = to; // only ever absolute
}
AVIOContext *reader(File *f)
{
    return avio_alloc_context(static_cast<uint8_t *>(av_malloc(kBuffer)), kBuffer, 0, f, [](void *p, uint8_t *to, int most) -> int {
        auto *f = static_cast<File *>(p);
        const qint64 n = f->stop && *f->stop ? -1 : f->file->read(f->at, reinterpret_cast<char *>(to), most);
        if (n > 0)
            f->at += n;
        return n > 0 ? int(n) : n == 0 ? AVERROR_EOF : AVERROR(EIO);
    }, nullptr, seek);
}
AVIOContext *writer(File *f)
{
    return avio_alloc_context(static_cast<uint8_t *>(av_malloc(kBuffer)), kBuffer, 1, f, nullptr, [](void *p, const uint8_t *from, int size) -> int {
        auto *f = static_cast<File *>(p);
        if (!f->file->write(f->at, reinterpret_cast<const char *>(from), size))
            return AVERROR(EIO);
        f->at += size;
        f->end = qMax(f->end, f->at);
        return size;
    }, seek);
}
void drop(AVIOContext *&io)
{
    if (io)
        av_freep(&io->buffer);
    avio_context_free(&io);
}
// What a packet says about its own format, or empty.
QByteArray format(AVCodecID codec, const AVPacket *p)
{
    const uint8_t *d = p->data;
    if (codec == AV_CODEC_ID_AAC)
        return p->size > 6 && d[0] == 0xff && (d[1] & 0xf6) == 0xf0 ? QByteArray{} + char(d[2] & 0xfd) + char(d[3] & 0xc0) : QByteArray();
    if ((codec != AV_CODEC_ID_H264 && codec != AV_CODEC_ID_HEVC) || !(p->flags & AV_PKT_FLAG_KEY))
        return {};
    const QByteArray start = QByteArray::fromRawData(reinterpret_cast<const char *>(d), qMin(p->size, 2048));
    for (qsizetype at = 0; (at = start.indexOf(QByteArrayView("\0\0\1", 3), at)) >= 0 && at + 3 < start.size(); at += 3) {
        const int unit = codec == AV_CODEC_ID_H264 ? start[at + 3] & 31 : (start[at + 3] >> 1) & 63;
        if (unit != (codec == AV_CODEC_ID_H264 ? 7 : 33))
            continue;
        qsizetype to = start.indexOf(QByteArrayView("\0\0\1", 3), at + 3);
        to = to < 0 ? start.size() : to;
        while (to > at + 4 && !start[to - 1])
            --to;
        return QByteArray(start.constData() + at + 3, to - at - 3);
    }
    return {};
}
struct Input {
    File file;
    AVIOContext *io;
    AVFormatContext *f = nullptr;
    Input(StorageFile &s, const std::atomic_bool *stop) : file{&s, stop}, io(reader(&file)) {}
    ~Input() { avformat_close_input(&f); drop(io); }
    bool open(const char *kind)
    {
        f = avformat_alloc_context();
        f->pb = io;
        f->flags |= AVFMT_FLAG_GENPTS;
        return avformat_open_input(&f, nullptr, kind ? av_find_input_format(kind) : nullptr, nullptr) >= 0 && avformat_find_stream_info(f, nullptr) >= 0;
    }
};
}

namespace Convert {
Result run(StorageFile &from, const std::function<std::shared_ptr<StorageFile>(const QString &)> &open, const std::atomic_bool &stop)
{
    av_log_set_level(AV_LOG_FATAL);
    Result r;
    const auto end = [&](Result::State s) { r.state = stop ? Result::Stopped : s; return r; };
    Input in(from, &stop);
    if (!in.open("mpegts"))
        return end(Result::Unfit);
    const int main = av_find_best_stream(in.f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (main < 0 || in.f->streams[main]->codecpar->width <= 0)
        return end(Result::Unfit);

    bool plain = true; // what every player knows from an mp4
    QHash<int, int> places;
    QList<int> kept;
    const int known = int(in.f->nb_streams);
    for (int i = 0; i < int(in.f->nb_streams); ++i) {
        const AVCodecParameters *c = in.f->streams[i]->codecpar;
        if (i == main)
            plain &= c->codec_id == AV_CODEC_ID_H264 || c->codec_id == AV_CODEC_ID_HEVC;
        else if (c->codec_type == AVMEDIA_TYPE_AUDIO && c->sample_rate > 0 && c->ch_layout.nb_channels > 0)
            plain &= c->codec_id == AV_CODEC_ID_AAC || c->codec_id == AV_CODEC_ID_AC3 || c->codec_id == AV_CODEC_ID_EAC3 || c->codec_id == AV_CODEC_ID_MP3;
        else if (c->codec_id == AV_CODEC_ID_DVB_SUBTITLE)
            plain = false;
        else {
            if (c->codec_type != AVMEDIA_TYPE_VIDEO && c->codec_type != AVMEDIA_TYPE_AUDIO)
                in.f->streams[i]->discard = AVDISCARD_ALL; // data that nothing else understands
            continue;
        }
        places[i] = int(kept.size());
        kept << i;
    }
    r.extension = plain ? QStringLiteral("mp4") : QStringLiteral("mkv");
    const auto target = open(r.extension);
    if (!target)
        return end(Result::Failed);
    File to{target.get()};
    AVFormatContext *out = nullptr;
    if (avformat_alloc_output_context2(&out, nullptr, plain ? "mp4" : "matroska", nullptr) < 0)
        return end(Result::Failed);
    AVIOContext *io = out->pb = writer(&to);
    const auto tidy = qScopeGuard([&] { avformat_free_context(out); drop(io); });
    out->avoid_negative_ts = AVFMT_AVOID_NEG_TS_DISABLED;
    for (const int i : std::as_const(kept)) {
        const AVStream *a = in.f->streams[i];
        AVStream *b = avformat_new_stream(out, nullptr);
        if (!b || avcodec_parameters_copy(b->codecpar, a->codecpar) < 0)
            return end(Result::Failed);
        b->codecpar->codec_tag = plain && a->codecpar->codec_id == AV_CODEC_ID_HEVC ? MKTAG('h', 'v', 'c', '1') : 0;
        b->time_base = {1, 90000};
        b->avg_frame_rate = a->avg_frame_rate;
        b->sample_aspect_ratio = a->sample_aspect_ratio.num ? a->sample_aspect_ratio : a->codecpar->sample_aspect_ratio;
        b->disposition = a->disposition & (AV_DISPOSITION_DEFAULT | AV_DISPOSITION_HEARING_IMPAIRED | AV_DISPOSITION_VISUAL_IMPAIRED | AV_DISPOSITION_DESCRIPTIONS);
        av_dict_copy(&b->metadata, a->metadata, 0); // the language
    }
    if (avformat_write_header(out, nullptr) < 0)
        return end(to.end || !io->error ? Result::Unfit : Result::Failed);

    // One clock for all of it, which goes on evenly where the stream was interrupted. The same as the commercials' one.
    constexpr AVRational kClock{1, 90000};
    qint64 first = AV_NOPTS_VALUE, last = 0, shift = 0;
    QList<qint64> before(kept.size(), AV_NOPTS_VALUE), written = before;
    QList<QByteArray> formats(kept.size());
    std::unique_ptr<AVPacket, void (*)(AVPacket *)> p(av_packet_alloc(), [](AVPacket *x) { av_packet_free(&x); });
    int rc;
    while ((rc = av_read_frame(in.f, p.get())) >= 0 && !stop) {
        const auto drop = qScopeGuard([&] { av_packet_unref(p.get()); });
        const int place = places.value(p->stream_index, -1);
        const AVCodecParameters *c = in.f->streams[p->stream_index]->codecpar;
        if (place < 0) {
            // Picture or sound that wasn't there at the beginning would be missing from the new file.
            if (c->codec_type == AVMEDIA_TYPE_VIDEO || c->codec_type == AVMEDIA_TYPE_AUDIO || p->stream_index >= known)
                return end(Result::Unfit);
            continue;
        }
        // The new file names the format once, at its beginning.
        if (const QByteArray now = format(c->codec_id, p.get()); !now.isEmpty() && now != formats[place]) {
            if (!formats[place].isEmpty())
                return end(Result::Unfit);
            formats[place] = now;
        }
        const AVRational base = in.f->streams[p->stream_index]->time_base;
        av_packet_rescale_ts(p.get(), base, kClock);
        if (p->dts == AV_NOPTS_VALUE)
            p->dts = p->pts;
        if (p->dts == AV_NOPTS_VALUE) { // right behind the one before it
            if (first == AV_NOPTS_VALUE || before[place] == AV_NOPTS_VALUE)
                continue;
            p->dts = before[place] + 1 - shift + first;
        }
        if (p->pts == AV_NOPTS_VALUE)
            p->pts = p->dts;
        if (p->stream_index == main) {
            const qint64 t = p->dts;
            if (first == AV_NOPTS_VALUE)
                first = last = t;
            if (t + shift < last - 2 * 90000 || t + shift > last + 10 * 90000)
                shift = last - t;
            last = qMax(last, t + shift);
            if (!r.pictures && !(p->flags & AV_PKT_FLAG_KEY))
                continue; // nothing could show these
            ++r.pictures;
        }
        if (first == AV_NOPTS_VALUE)
            continue;
        const qint64 ahead = qMax<qint64>(p->pts - p->dts, 0);
        const qint64 dts = p->dts + shift - first;
        if (p->stream_index != main && (dts < 0 || std::abs(dts - (last - first)) > 15 * 90000))
            continue; // sound from before the first picture, or from the other side of an interruption
        before[place] = dts;
        p->dts = dts;
        p->pts = dts + ahead;
        p->stream_index = place;
        p->pos = -1;
        r.length = qMax(r.length, double(dts) / 90000);
        av_packet_rescale_ts(p.get(), kClock, out->streams[place]->time_base);
        if (written[place] != AV_NOPTS_VALUE)
            p->dts = qMax(p->dts, written[place] + 1); // both sides of an interruption can overlap
        written[place] = p->dts;
        p->pts = qMax(p->pts, p->dts);
        if (av_interleaved_write_frame(out, p.get()) < 0)
            return end(Result::Failed);
    }
    if (stop || rc != AVERROR_EOF || !r.pictures || av_write_trailer(out) < 0)
        return end(Result::Failed);
    avio_flush(io);
    return end(io->error < 0 ? Result::Failed : Result::Done);
}

bool check(StorageFile &file, const Result &expected)
{
    Input in(file, nullptr);
    if (!in.open(nullptr))
        return false;
    const int video = av_find_best_stream(in.f, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (video < 0 || std::abs(double(in.f->duration) / AV_TIME_BASE - expected.length) > qMax(3.0, expected.length * 0.01))
        return false;
    const qint64 pictures = in.f->streams[video]->nb_frames; // an mkv doesn't say
    return !pictures || pictures == expected.pictures;
}
}
