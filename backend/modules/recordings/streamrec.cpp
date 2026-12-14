#include "streamrec.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <vector>

#ifdef EVO_FFMPEG
extern "C" {
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/mathematics.h>
}
#endif

namespace evo {
namespace rec {

namespace {

int64_t monoMs()
{
	using namespace std::chrono;
	return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

bool StreamRecorder::start(const std::string &url, const std::string &headers, const std::string &path, std::string &error)
{
	stop();
#ifndef EVO_FFMPEG
	(void)url;
	(void)headers;
	(void)path;
	error = "IPTV-Aufnahmen brauchen FFmpeg";
	return false;
#else
	file_ = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_LARGEFILE, 0644);
	if (file_ < 0) {
		error = path + ": " + strerror(errno);
		return false;
	}
	url_ = url;
	headers_ = headers;
	bytes_ = 0;
	dropped_ = 0;
	{
		std::lock_guard<std::mutex> l(m_);
		failure_.clear();
	}
	quit_ = false;
	running_ = true;
	thread_ = std::thread([this] { run(); });
	return true;
#endif
}

void StreamRecorder::stop()
{
	quit_ = true;
	if (thread_.joinable())
		thread_.join();
	if (file_ >= 0) {
		::fsync(file_);
		::close(file_);
		file_ = -1;
	}
	running_ = false;
}

std::string StreamRecorder::failure() const
{
	std::lock_guard<std::mutex> l(m_);
	return running_ ? std::string() : failure_;
}

bool StreamRecorder::fail(const std::string &why)
{
	std::lock_guard<std::mutex> l(m_);
	if (failure_.empty())
		failure_ = why;
	return false;
}

bool StreamRecorder::failed() const
{
	std::lock_guard<std::mutex> l(m_);
	return !failure_.empty();
}

bool StreamRecorder::interrupted() const
{
	if (quit_)
		return true;
	int64_t d = deadline_;
	return d && monoMs() > d;
}

int StreamRecorder::write(const uint8_t *buf, int size)
{
	int off = 0;
	while (off < size) {
		ssize_t w = ::write(file_, buf + off, size - off);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			fail(std::string("Schreibfehler: ") + strerror(errno));
			return -errno;
		}
		off += (int)w;
	}
	bytes_ += size;
	if (bytes_ - dropped_ >= (16u << 20)) {
		::fdatasync(file_);
		::posix_fadvise(file_, 0, 0, POSIX_FADV_DONTNEED);
		dropped_ = bytes_;
		struct statvfs v;
		if (::fstatvfs(file_, &v) == 0 && (uint64_t)v.f_bavail * v.f_frsize < (200ull << 20)) {
			fail("Datenträger voll");
			return -ENOSPC;
		}
	}
	return size;
}

#ifdef EVO_FFMPEG

namespace {

int writeCb(void *opaque, const uint8_t *buf, int size) { return static_cast<StreamRecorder *>(opaque)->write(buf, size); }

int interruptCb(void *opaque) { return static_cast<StreamRecorder *>(opaque)->interrupted() ? 1 : 0; }

std::string avErr(int e)
{
	char b[AV_ERROR_MAX_STRING_SIZE] = {0};
	av_strerror(e, b, sizeof b);
	return b;
}

/** one connection: input opened, output muxer on the file; streams that
 *  are neither video, audio nor subtitles are left out */
struct Session {
	AVFormatContext *in = nullptr, *out = nullptr;
	AVIOContext *io = nullptr;
	std::vector<int> map;	      // input stream → output stream, -1 = dropped
	std::vector<int64_t> lastDts; // per output stream, its time base
	bool header = false;

	~Session()
	{
		if (out) {
			if (header)
				av_write_trailer(out);
			avformat_free_context(out);
		}
		if (io) {
			avio_flush(io);
			av_freep(&io->buffer);
			avio_context_free(&io);
		}
		if (in)
			avformat_close_input(&in);
	}
};

} // namespace

void StreamRecorder::run()
{
	static const int64_t kGiveUpMs = 60000;
	int64_t lastData = monoMs();
	std::string lastError = "keine Daten";
	for (bool first = true; !quit_; first = false) {
		// a pause before connecting again
		for (int i = 0; !first && i < 20 && !quit_; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if (quit_)
			break;
		if (monoMs() - lastData > kGiveUpMs) {
			fail("Stream: " + lastError);
			break;
		}
		Session s;
		s.in = avformat_alloc_context();
		s.in->interrupt_callback.callback = interruptCb;
		s.in->interrupt_callback.opaque = this;
		AVDictionary *o = nullptr;
		if (!headers_.empty())
			av_dict_set(&o, "headers", headers_.c_str(), 0);
		av_dict_set(&o, "reconnect", "1", 0);
		av_dict_set(&o, "reconnect_streamed", "1", 0);
		av_dict_set(&o, "reconnect_delay_max", "5", 0);
		av_dict_set(&o, "rw_timeout", "15000000", 0); // µs
		deadline_ = monoMs() + 30000;
		int e = avformat_open_input(&s.in, url_.c_str(), nullptr, &o);
		av_dict_free(&o);
		if (e < 0) {
			// a failed open frees and NULLs the context
			deadline_ = 0;
			lastError = avErr(e);
			continue;
		}
		e = avformat_find_stream_info(s.in, nullptr);
		deadline_ = 0;
		if (e < 0) {
			lastError = avErr(e);
			continue;
		}
		if (avformat_alloc_output_context2(&s.out, nullptr, "mpegts", nullptr) < 0 || !s.out) {
			fail("FFmpeg ohne MPEG-TS-Muxer");
			break;
		}
		const int kBuf = 188 * 1024;
		uint8_t *buf = (uint8_t *)av_malloc(kBuf);
		s.io = avio_alloc_context(buf, kBuf, 1, this, nullptr, writeCb, nullptr);
		s.out->pb = s.io;
		s.map.assign(s.in->nb_streams, -1);
		for (unsigned i = 0; i < s.in->nb_streams; i++) {
			AVCodecParameters *p = s.in->streams[i]->codecpar;
			if (p->codec_type != AVMEDIA_TYPE_VIDEO && p->codec_type != AVMEDIA_TYPE_AUDIO &&
			    p->codec_type != AVMEDIA_TYPE_SUBTITLE)
				continue;
			// streams HLS offers as variants but does not load
			if (s.in->streams[i]->discard == AVDISCARD_ALL)
				continue;
			AVStream *os = avformat_new_stream(s.out, nullptr);
			if (!os || avcodec_parameters_copy(os->codecpar, p) < 0)
				continue;
			os->codecpar->codec_tag = 0;
			os->time_base = s.in->streams[i]->time_base;
			if (const AVDictionaryEntry *l = av_dict_get(s.in->streams[i]->metadata, "language", nullptr, 0))
				av_dict_set(&os->metadata, "language", l->value, 0);
			s.map[i] = os->index;
		}
		if (!s.out->nb_streams) {
			lastError = "keine Video- oder Audiospur";
			continue;
		}
		s.lastDts.assign(s.out->nb_streams, AV_NOPTS_VALUE);
		if ((e = avformat_write_header(s.out, nullptr)) < 0) {
			lastError = avErr(e);
			continue;
		}
		s.header = true;
		AVPacket *pkt = av_packet_alloc();
		while (!quit_) {
			deadline_ = monoMs() + 20000;
			e = av_read_frame(s.in, pkt);
			deadline_ = 0;
			if (e < 0) {
				lastError = e == AVERROR_EOF ? "Stream zu Ende" : avErr(e);
				break;
			}
			int si = pkt->stream_index;
			int os = si < (int)s.map.size() ? s.map[si] : -1;
			if (os < 0) {
				av_packet_unref(pkt);
				continue;
			}
			AVStream *ist = s.in->streams[si], *ost = s.out->streams[os];
			pkt->stream_index = os;
			av_packet_rescale_ts(pkt, ist->time_base, ost->time_base);
			pkt->pos = -1;
			// the muxer refuses a DTS that does not grow (stream switches, glitches)
			int64_t &last = s.lastDts[os];
			if (pkt->dts != AV_NOPTS_VALUE && last != AV_NOPTS_VALUE && pkt->dts <= last) {
				pkt->dts = last + 1;
				if (pkt->pts != AV_NOPTS_VALUE && pkt->pts < pkt->dts)
					pkt->pts = pkt->dts;
			}
			if (pkt->dts != AV_NOPTS_VALUE)
				last = pkt->dts;
			e = av_interleaved_write_frame(s.out, pkt);
			av_packet_unref(pkt);
			if (e < 0 && failed())
				break; // write error, disc full
			lastData = monoMs();
		}
		av_packet_free(&pkt);
		if (failed())
			break;
	}
	running_ = false;
}

#else

void StreamRecorder::run() { running_ = false; }

#endif

} // namespace rec
} // namespace evo
