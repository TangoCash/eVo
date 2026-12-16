// A spectrum of what plays: the decoded PCM libeplayer3 hands over
// (eplayer3_pcm_tap: only what it decodes itself, FLAC, Vorbis, Opus, WAV
// and the like — MP3, AAC, AC3 go to the hardware decoder unseen), kept
// with its PTS, so the bands belong to the moment heard, not the one
// written (the sink or decoder buffer runs ahead).
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace evo {
namespace player {

class Spectrum {
public:
	static constexpr int kBands = 32;
	static constexpr int kFft = 2048;

	explicit Spectrum(double seconds = 8);

	/** forget all (a new playback, a jump) */
	void reset();

	/** interleaved S16 frames, pts (90 kHz) of the first */
	void push(const int16_t *data, size_t frames, int channels, int rate, int64_t pts);

	/** the bands 0..100 (low to high, 40 Hz to 16 kHz, log spaced) at pts,
	 *  falling slowly (each call one frame); false: no samples there */
	bool bands(int64_t pts, std::vector<int> &out);

	/** the bands of a block of mono samples, -dB below full scale mapped
	 *  to 0..100 (0: -72 dB or less); kFft samples, no smoothing */
	static void analyse(const float *mono, int rate, float out[kBands]);

private:
	std::mutex m_;
	std::vector<float> ring_; // mono, -1..1
	uint64_t written_ = 0;    // samples ever written
	uint64_t validFrom_ = 0;  // first sample of the current timeline
	int rate_ = 0;
	int64_t anchorPts_ = -1; // pts of sample anchorIdx_
	uint64_t anchorIdx_ = 0;
	float level_[kBands] = {};
};

} // namespace player
} // namespace evo
