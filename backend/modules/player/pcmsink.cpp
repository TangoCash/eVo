#include "pcmsink.h"

#ifdef EVO_EPLAYER3
#include <alsa/asoundlib.h>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unistd.h>

extern "C" {
#include <common.h>
#include <misc.h>
}

namespace {

// every ALSA call under m; write waits outside it, so clear/close come
// through while it waits for room
std::mutex m;
snd_pcm_t *pcm = nullptr;
int frameBytes = 4;
int rateHz = 48000;
std::atomic<unsigned> generation{0}; // clear/close: a waiting write gives up
bool paused = false;

void closeLocked()
{
	if (pcm) {
		snd_pcm_drop(pcm);
		snd_pcm_close(pcm);
		pcm = nullptr;
	}
	paused = false;
}

int sinkOpen(int rate, int channels)
{
	std::lock_guard<std::mutex> l(m);
	closeLocked();
	generation++;
	if (rate <= 0 || channels <= 0 || channels > 8)
		return -1;
	if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) < 0) {
		pcm = nullptr;
		return -1;
	}
	// 200 ms in the card: short enough for pause and jumps
	if (snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16, SND_PCM_ACCESS_RW_INTERLEAVED, channels, rate, 1, 200000) < 0) {
		closeLocked();
		return -1;
	}
	frameBytes = 2 * channels;
	rateHz = rate;
	return 0;
}

int sinkWrite(const uint8_t *data, uint32_t len)
{
	unsigned gen = generation;
	snd_pcm_uframes_t left = len / frameBytes;
	while (left > 0) {
		{
			std::lock_guard<std::mutex> l(m);
			if (!pcm || gen != generation)
				return 0; // dropped
			if (!paused) {
				snd_pcm_sframes_t n = snd_pcm_writei(pcm, data, left);
				if (n == -EAGAIN)
					n = 0;
				else if (n < 0)
					n = snd_pcm_recover(pcm, (int)n, 1) < 0 ? -1 : 0;
				if (n < 0)
					return -1;
				data += n * frameBytes;
				left -= n;
				if (!left)
					break;
			}
		}
		usleep(10000);
	}
	return (int)len;
}

void sinkPause(int on)
{
	std::lock_guard<std::mutex> l(m);
	if (!pcm || paused == !!on)
		return;
	paused = on;
	// not every card pauses: then what waits is dropped
	if (snd_pcm_pause(pcm, on) < 0 && on)
		snd_pcm_drop(pcm);
	else if (!on && snd_pcm_state(pcm) == SND_PCM_STATE_SETUP)
		snd_pcm_prepare(pcm);
}

void sinkClear()
{
	std::lock_guard<std::mutex> l(m);
	generation++;
	if (pcm) {
		snd_pcm_drop(pcm);
		snd_pcm_prepare(pcm);
		if (paused)
			snd_pcm_pause(pcm, 1);
	}
}

void sinkClose()
{
	std::lock_guard<std::mutex> l(m);
	generation++;
	closeLocked();
}

int sinkDelay()
{
	std::lock_guard<std::mutex> l(m);
	snd_pcm_sframes_t d = 0;
	if (!pcm || snd_pcm_delay(pcm, &d) < 0 || d < 0)
		return 0;
	return (int)(d * 1000 / rateHz);
}

PcmSink_t alsaSink = {sinkOpen, sinkWrite, sinkPause, sinkClear, sinkClose, sinkDelay};

} // namespace

namespace evo {
namespace player {

bool installPcmSink()
{
	const char *want = getenv("EVO_PCM_SINK");
	bool on = want ? !strcmp(want, "alsa") : GetSTBType() == STB_HISILICON;
	eplayer3_pcm_sink = on ? &alsaSink : nullptr;
	return on;
}

namespace {
PcmTapFn tapFn = nullptr;
void tapThunk(const uint8_t *data, uint32_t len, int64_t pts, int rate, int channels)
{
	if (PcmTapFn f = tapFn)
		f(data, len, pts, rate, channels);
}
} // namespace

void setPcmTap(PcmTapFn fn)
{
	tapFn = fn;
	eplayer3_pcm_tap = fn ? tapThunk : nullptr;
}

} // namespace player
} // namespace evo

#else

namespace evo {
namespace player {
bool installPcmSink() { return false; }
void setPcmTap(PcmTapFn) {}
} // namespace player
} // namespace evo

#endif
