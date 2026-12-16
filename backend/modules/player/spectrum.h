// A spectrum of what plays: the decoded PCM libeplayer3 hands over
// (eplayer3_pcm_tap: only what it decodes itself, FLAC, Vorbis, Opus, WAV
// and the like; MP3, AAC, AC3 ... decoded once more only for it), analysed
// as it comes and kept by PTS, so the bands belong to the moment heard, not
// the one written (the sink or decoder buffer runs ahead, a whole MP3).
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

namespace evo {
namespace player {

class Spectrum {
public:
	static constexpr int kBands = 32;
	static constexpr int kFft = 2048;
	static constexpr int kHop = 1024; // a spectrum every 1024 samples (~23 ms)

	/** keeps the spectra of up to `seconds` ahead of what is heard: the
	 *  decoder's buffer (a whole MP3 is read at once) */
	explicit Spectrum(double seconds = 180);

	/** forget all (a new playback) */
	void reset();

	/** interleaved S16 frames, pts (90 kHz) of the first */
	void push(const int16_t *data, size_t frames, int channels, int rate, int64_t pts);

	/** the bands 0..100 (low to high, 40 Hz to 16 kHz, log spaced) at pts,
	 *  falling slowly (each call one frame); false: none within 50 ms */
	bool bands(int64_t pts, std::vector<int> &out);

	/** the bands of a block of mono samples, -dB below full scale mapped
	 *  to 0..100 (0: -72 dB or less); kFft samples, no smoothing */
	static void analyse(const float *mono, int rate, float out[kBands]);

private:
	struct Frame {
		uint8_t b[kBands];
	};
	std::mutex m_;
	size_t maxFrames_;
	std::map<int64_t, Frame> frames_; // by the pts of the window's middle
	std::deque<int64_t> order_;        // pts in the order they came, for dropping
	std::vector<float> pending_;       // mono samples not analysed yet
	int64_t pendingPts_ = -1;          // pts of pending_[0]
	int rate_ = 0;
	float level_[kBands] = {};
};

} // namespace player
} // namespace evo
